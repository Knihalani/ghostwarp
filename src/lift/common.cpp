// Normal form, memory proof and queries, see patterns.h.
#include "lift/patterns.h"

#include <algorithm>
#include <numeric>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "lift/effects.h"

namespace gw::lift {

// ---- queries --------------------------------------------------------------------------------------------------------------------------------------

bool depends_on(E e, int s) { return uses(e, [s](int x) { return x == s; }, no_expr); }
// s must not hide in products, quotients or loaded values.
static bool affine(const Poly& p, int s, int64_t& c) {
  bool linear;
  c = linear_coef(p, s, &linear);
  return linear && !uses(p - symbol(s, c), s);
}
int64_t stride(const Poly& p, int s) {
  int64_t c;
  if (!affine(p, s, c)) refuse("address is not affine");
  return c;
}
bool linear(const Poly& p, const std::vector<int>& only) {
  for (const auto& x : p.terms) {
    if (!x.first) continue;
    if (degree(x.first) != 1 || std::find(only.begin(), only.end(), factor(x.first, 0)) == only.end()) return false;
  }
  return true;
}
LoadRef load_ref(E e) {
  if (e->k != Kind::Load) refuse("not a plain load");
  LoadRef r;
  r.ty = e->ty;
  r.base = split_address(e->p, r.addr);
  if (symbol_info(r.base).k != SymbolKind::Base) refuse("load of shared memory");
  r.slot = symbol_info(r.base).axis;
  return r;
}
E sole(E e) {
  if (e->k == Kind::Int)
    if (const E a = sole_atom(e->p)) return a;
  return e;
}
static E detached_steps(E e) {
  size_t loops = e->steps.size();
  while (loops && !e->steps[loops - 1].loop) loops--;
  if (!loops || loops == e->steps.size()) return e;
  const bool is_real = is_float(e->ty);
  E c = make_fold(e->a[0], std::vector<Step>(e->steps.begin(), e->steps.begin() + long(loops)));
  if (!is_real) c = make_int(poly_of(c), e->ty);
  for (size_t i = loops; i < e->steps.size(); i++) {
    const Step& n = e->steps[i];
    E r = nullptr;
    switch (n.op) {
      case StepOp::Add: r = make_raw_op(Op::FAdd, e->ty, {c, n.x}); break;
      case StepOp::Sub: r = make_raw_op(Op::FSub, e->ty, {c, n.x}); break;
      case StepOp::Fma: r = make_raw_op(Op::Fma, e->ty, {n.x, n.y, c}); break;
      case StepOp::Mul: r = make_raw_op(Op::FMul, e->ty, {c, n.x}); break;
      case StepOp::FMin: r = make_raw_op(Op::FMin, e->ty, {c, n.x}); break;
      case StepOp::FMax: r = make_raw_op(Op::FMax, e->ty, {c, n.x}); break;
      case StepOp::IAdd: r = make_int(poly_of(c) + poly_of(n.x), e->ty); break;
      default: return e;
    }
    if (n.guard && !is_real) return e;
    c = n.guard ? make_select(n.guard, r, c) : r;
  }
  return c;
}
using Detached = std::unordered_map<E, E>;
static E detach(E e, Detached& known);
static E detach_inside(E e, Detached& known) {
  if (e->k == Kind::Fold) return detached_steps(e);
  bool changed = false;
  std::vector<E> a;
  for (E x : e->a) a.push_back(detach(x, known)), changed |= a.back() != x;
  if (e->k == Kind::Int) {
    Poly sum;
    for (const auto& t : e->p.terms) {
      Poly product = constant(t.second);
      for (int i = 0; i < 4 && factor(t.first, i); i++) {
        const int s = factor(t.first, i);
        const Symbol S = symbol_info(s);
        const E q = S.k == SymbolKind::Atom ? detach(S.e, known) : S.e;
        changed |= q != S.e;
        product = product * (q != S.e ? poly_of(q) : symbol(s));
      }
      sum = sum + product;
    }
    return changed ? make_int(sum, e->ty) : e;
  }
  if (!changed) return e;
  if (e->k == Kind::Op) return make_raw_op(e->op, e->ty, a);
  if (e->k == Kind::Select) return make_select(a[0], a[1], a[2]);
  if (e->k == Kind::FCmp) return make_fcmp(e->aux, a[0], a[1]);
  return e;
}
static E detach(E e, Detached& known) {
  if (const auto it = known.find(e); it != known.end()) return it->second;
  const E r = detach_inside(e, known);
  known[e] = r;
  return r;
}
E detach(E e) {
  Detached known;
  return detach(e, known);
}
static void collect_folds(E e, std::vector<E>& out, std::unordered_set<E>& seen) {
  if (!seen.insert(e).second) return;
  if (e->k == Kind::Fold || e->k == Kind::Recurrence) {
    if (std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    return;
  }
  for (E x : e->a) collect_folds(x, out, seen);
  for (const auto& t : e->p.terms)
    for (int i = 0; i < 4 && factor(t.first, i); i++)
      if (const Symbol& S = symbol_info(factor(t.first, i)); S.k == SymbolKind::Atom) collect_folds(S.e, out, seen);
}
std::vector<E> folds_in(E e) {
  std::vector<E> out;
  std::unordered_set<E> seen;
  collect_folds(e, out, seen);
  return out;
}
int64_t constant_value(const Poly& p) {
  if (!p.is_constant()) refuse("inner trip count varies");
  return p.constant_term();
}
std::vector<int> counters_of(const std::vector<Axis>& d) {
  std::vector<int> r;
  for (const auto& x : d) r.push_back(x.counter);
  return r;
}
std::optional<Factors> product_of(const Step& n) {
  if (n.loop || n.guard) return {};
  auto strip = [](E e, bool& neg) {
    while (e->k == Kind::Op && e->op == Op::FNeg) e = e->a[0], neg = !neg;
    return e;
  };
  Factors m{nullptr, nullptr, false, false};
  if (n.op == StepOp::Fma) {
    m.fused = true;
    m.a = strip(n.x, m.negated), m.b = strip(n.y, m.negated);
    return m;
  }
  if (n.op == StepOp::Add || n.op == StepOp::Sub) {
    m.negated = n.op == StepOp::Sub;
    E x = strip(n.x, m.negated);
    if (x->k != Kind::Op || x->op != Op::FMul) return {};
    m.a = strip(x->a[0], m.negated), m.b = strip(x->a[1], m.negated);
    return m;
  }
  if (n.op == StepOp::IAdd && n.x->k == Kind::Int && n.x->p.terms.size() == 1) {
    const auto& [factors, c] = n.x->p.terms[0];
    if ((c != 1 && c != -1) || degree(factors) != 2) return {};
    m.negated = c < 0;
    m.a = symbol_info(factor(factors, 0)).e, m.b = symbol_info(factor(factors, 1)).e;  // null if it is no atom
    if (!m.a || !m.b) return {};
    return m;
  }
  return {};
}
Nest flatten(const std::vector<Step>& v) {
  Nest r;
  const std::vector<Step>* p = &v;
  while (p->size() == 1 && (*p)[0].loop) {
    r.loops.push_back({(*p)[0].counter, (*p)[0].T});
    p = &(*p)[0].body;
  }
  r.body = *p;
  return r;
}
int64_t chunks_for(double ns, int64_t most) {
  if (ns < rt::parallel_threshold_ns()) return 1;
  return std::clamp<int64_t>(int64_t(ns / 20000) + 1, 1, std::max<int64_t>(1, std::min<int64_t>(most, 4 * int64_t(rt::num_slots()))));
}
double shared_ns(double ns) { return ns < rt::parallel_threshold_ns() ? ns : ns / rt::num_slots() + 1000; }

// ---- concrete integers ----------------------------------------------------------------------------------------------------------------------------

int64_t IntEval::of(const Poly& p) {
  int64_t r = 0;
  for (const auto& t : p.terms) {
    int64_t v = t.second;
    for (int i = 0; i < 4 && factor(t.first, i); i++) v *= symbol_value(factor(t.first, i));
    r += v;
  }
  return r;
}
int64_t IntEval::symbol_value(int s) {
  if (const auto it = env.find(s); it != env.end()) return it->second;
  const Symbol& S = symbol_info(s);
  if (S.k == SymbolKind::Quotient) {
    const int64_t v = of(S.P);
    return v >= 0 ? v / S.d : -((-v + S.d - 1) / S.d);
  }
  if (S.k != SymbolKind::Atom) refuse("an index that depends on something else");
  const int64_t v = value(S.e);
  const int bits = bits_of(S.e->ty);  // the representative that the atom stands for
  if (bits == 64) return v;
  return S.lo >= 0 ? v & ((int64_t(1) << bits) - 1) : sign_extended(v, bits);
}
int64_t IntEval::value(E e) {
  if (!given.empty())
    if (auto it = given.find(e); it != given.end()) return it->second;
  switch (e->k) {
    case Kind::Int: return of(e->p);
    case Kind::Select: return value(truth(e->a[0]) ? e->a[1] : e->a[2]);
    case Kind::Op: {
      const int w = bits_of(e->ty);
      auto s = [&](int i) { return w == 64 ? value(e->a[size_t(i)]) : int64_t(int32_t(value(e->a[size_t(i)]))); };
      auto u = [&](int i) { return w == 64 ? uint64_t(value(e->a[size_t(i)])) : uint64_t(uint32_t(value(e->a[size_t(i)]))); };
      if (w != 32 && w != 64) break;
      switch (e->op) {
        case Op::IMin: return std::min(s(0), s(1));
        case Op::IMax: return std::max(s(0), s(1));
        case Op::UMin: return int64_t(std::min(u(0), u(1)));
        case Op::UMax: return int64_t(std::max(u(0), u(1)));
        case Op::IAnd: return int64_t(u(0) & u(1));
        case Op::IOr: return int64_t(u(0) | u(1));
        case Op::IXor: return int64_t(u(0) ^ u(1));
        case Op::IDivS: return s(1) ? s(0) / s(1) : 0;
        case Op::IDivU: return u(1) ? int64_t(u(0) / u(1)) : 0;
        case Op::IRemS: return s(1) ? s(0) % s(1) : 0;
        case Op::IRemU: return u(1) ? int64_t(u(0) % u(1)) : 0;
        case Op::IAShr: return u(1) < unsigned(w) ? s(0) >> u(1) : (s(0) < 0 ? -1 : 0);
        case Op::ILShr: return u(1) < unsigned(w) ? int64_t(u(0) >> u(1)) : 0;
        case Op::IShl: return u(1) < unsigned(w) ? int64_t(u(0) << u(1)) : 0;
        default: break;
      }
      break;
    }
    default: break;
  }
  refuse("index expression");
}
bool IntEval::truth(E e) {
  switch (e->k) {
    case Kind::True: return true;
    case Kind::False: return false;
    case Kind::AtLeastZero: return of(e->p) >= 0;
    case Kind::IsZero: return of(e->p) == 0;
    case Kind::Not: return !truth(e->a[0]);
    case Kind::And:
      for (E x : e->a)
        if (!truth(x)) return false;
      return true;
    case Kind::Or:
      for (E x : e->a)
        if (truth(x)) return true;
      return false;
    default: refuse("condition depends on data");
  }
}

// ---- iteration box --------------------------------------------------------------------------------------------------------------------------------

static void substitute_all(Store& n, Substitution& S) {
  n.addr = substitute(n.addr, S);
  n.val = substitute(n.val, S);
  for (E& g : n.guards) g = substitute(g, S);
}
// All d in quotients s / d inside n.
static std::set<int64_t> divisors_of(const Store& n, int s) {
  std::set<int64_t> found;
  const SymbolTest look = [&](int x) {
    const Symbol& S = symbol_info(x);
    if (S.k == SymbolKind::Quotient && S.P == symbol(s)) found.insert(S.d);
    return false;
  };
  uses(n.addr, look, no_expr);
  uses(n.val, look, no_expr);
  for (E x : n.guards) uses(x, look, no_expr);
  return found;
}
struct Interval {
  int counter;
  int64_t lo, hi;  // lo <= counter < hi
};
// Turns a condition a * s + b >= 0 on a single counter into a bound of it.
static bool clip(std::vector<Interval>& box, E g) {
  if (g->k != Kind::AtLeastZero || g->p.terms.empty()) return false;
  const auto& [factors, a] = g->p.terms.back();
  if (degree(factors) != 1 || g->p.terms.size() - (g->p.terms[0].first == 0) != 1) return false;
  const auto q = std::find_if(box.begin(), box.end(), [s = factor(factors, 0)](const Interval& x) { return x.counter == s; });
  if (q == box.end()) return false;
  const int64_t b = g->p.constant_term();
  if (a > 0) q->lo = std::max(q->lo, b >= 0 ? -(b / a) : (-b + a - 1) / a);
  else q->hi = std::min(q->hi, (b >= 0 ? b / -a : -1) + 1);
  return true;
}
// Replaces a counter by new ones that start at 0; more than one if n divides it. Returns whether that may let further guards become bounds.
static bool restart_counter(const Store& n, const Interval& q, bool first_round, Substitution& s, std::vector<Interval>& box) {
  const int64_t extent = q.hi - q.lo;
  if (extent <= 0) refuse("nothing is stored");
  const auto counter = [&box, &q](const char* name, int64_t e) {
    const int c = new_symbol(SymbolKind::Free, name + std::to_string(q.counter), 0, e - 1);
    box.push_back({c, 0, e});
    return symbol(c);
  };
  if (extent == 1) {
    s.symbols[q.counter] = constant(q.lo);
    return q.lo || first_round;
  }
  const std::set<int64_t> divisors = divisors_of(n, q.counter);
  if (divisors.empty()) {
    s.symbols[q.counter] = counter("i", extent) + constant(q.lo);
    return false;
  }
  const int64_t d = *divisors.begin();
  if (divisors.size() > 1) refuse("a thread id that is divided by several constants");
  if (q.lo != 0) refuse("a linear thread id that does not start at 0");
  if (extent > d && extent % d) refuse("a linear thread id whose range is not a whole number of rows");
  const Poly row = extent > d ? counter("q", extent / d) * d : Poly();
  s.symbols[q.counter] = row + counter("r", std::min(extent, d));
  return true;
}
Store normalise(const Summary& summary, const Effect& e) {
  Store n{e.kind, e.base, symbol_info(e.base).axis, e.addr, e.ty, e.val, {}, {}, e.op, e.seq};
  conjuncts(e.pred, n.guards);
  std::vector<Interval> box;
  for (int a = 0; a < 3; a++) box.push_back({summary.gid[a], 0, summary.extent[a]});
  for (const Dim& l : e.loops) {
    if (!l.T.is_constant()) refuse("an iteration space that is no box");
    box.push_back({l.counter, 0, l.T.constant_term()});
  }
  bool again = true;
  for (int round = 0; round < 4 && again; round++) {
    std::erase_if(n.guards, [&box](E g) {
      if (g->k == Kind::False) refuse("nothing is stored");
      return g->k == Kind::True || clip(box, g);
    });
    std::vector<Interval> next;
    Substitution s;
    again = !n.guards.empty() && round == 0;
    for (const Interval& q : box) again |= restart_counter(n, q, round == 0, s, next);
    substitute_all(n, s);
    box = std::move(next);
  }
  std::erase_if(n.guards, [](E g) { return g->k == Kind::True; });
  for (const Interval& q : box) n.dims.push_back({q.counter, q.hi - q.lo});
  const auto is_address = [](int x) { return symbol_info(x).k == SymbolKind::Base; };
  const auto look = [&](const auto& e) {  // addresses may only occur as the bases of loads
    return uses(e, no_symbol, [&](E x) {
      if (x->k == Kind::Load) return false;
      return std::any_of(x->p.terms.begin(), x->p.terms.end(), [&](const auto& t) { return degree(t.first) == 1 && is_address(factor(t.first, 0)); });
    });
  };
  if (look(n.val) || std::any_of(n.guards.begin(), n.guards.end(), look)) refuse("a value that depends on where a buffer is");
  return n;
}

// ---- memory proof ---------------------------------------------------------------------------------------------------------------------------------

// Do different points of the box store to different cells?
static bool injective(const Store& n) {
  std::vector<std::pair<int64_t, int64_t>> strides;  // and extents
  for (const Axis& d : n.dims) {
    int64_t c;
    if (!affine(n.addr, d.counter, c) || c == 0) return false;
    strides.push_back({std::llabs(c), d.extent});
  }
  std::sort(strides.begin(), strides.end());
  Int128 span = size_of(n.val);  // bytes covered so far
  for (const auto& [stride, extent] : strides) {
    if (stride < span) return false;
    span += Int128(stride) * (extent - 1);
  }
  return true;
}
// Different thread ids and counters occur in a and b under the same names, so distances mean nothing here: compares ranges and residues.
static bool disjoint_stores(const Store& a, const Store& b) {
  const Bounds x = range(a.addr), y = range(b.addr);
  const int a_bytes = size_of(a.val), b_bytes = size_of(b.val);
  if (x.known() && y.known() && (y.lo >= x.hi + a_bytes || x.lo >= y.hi + b_bytes)) return true;
  int64_t g = 0;
  for (const Poly* p : {&a.addr, &b.addr})
    for (const auto& t : p->terms)
      if (t.first) g = std::gcd(g, t.second);
  if (g <= 1) return false;
  const int64_t r = ((b.addr.constant_term() - a.addr.constant_term()) % g + g) % g;
  return r >= a_bytes && g - r >= b_bytes;
}
static bool same_cells(const Store& a, const Store& b) {
  if (a.base != b.base || bits_of(a.ty) != bits_of(b.ty) || a.dims.size() != b.dims.size() || !a.guards.empty() || !b.guards.empty()) return false;
  if (a.addr.constant_term() != b.addr.constant_term() || !linear(a.addr, counters_of(a.dims)) || !linear(b.addr, counters_of(b.dims))) return false;
  std::multiset<std::pair<int64_t, int64_t>> x, y;
  for (const Axis& d : a.dims) x.insert({stride(a.addr, d.counter), d.extent});
  for (const Axis& d : b.dims) y.insert({stride(b.addr, d.counter), d.extent});
  return x == y;
}
static Access bounded_access(int slot, const Poly& addr, int bytes, bool write) {
  for (const auto& x : addr.terms)
    if (x.second % bytes) refuse("a misaligned access");
  const Bounds r = range(addr);
  const Int128 limit = Int128(1) << 46;
  if (!r.known() || r.hi > limit || r.lo < -limit) refuse("an access without known bounds");
  return {slot, int64_t(r.lo), int64_t(r.hi) + bytes, write, bytes};
}
std::vector<Access> check_memory(std::vector<Store>& v) {
  for (size_t j = 0; j < v.size(); j++)  // a store that a later one overwrites completely is dead: nobody reads written cells, see below
    for (size_t i = 0; i < j;) {
      if (v[i].kind == Effect::Set && v[j].kind == Effect::Set && same_cells(v[i], v[j])) v.erase(v.begin() + long(i)), j--;
      else i++;
    }
  std::set<int> written;
  for (const Store& n : v) written.insert(n.base);
  for (size_t i = 0; i < v.size(); i++)
    for (size_t j = i + 1; j < v.size(); j++) {
      const bool commute = v[i].kind == Effect::Atomic && v[j].kind == Effect::Atomic && v[i].op == v[j].op && v[i].ty == v[j].ty;
      if (v[i].base == v[j].base && !commute && !disjoint_stores(v[i], v[j])) refuse("two stores that may hit the same cell");
    }
  std::vector<Access> all;
  for (const Store& n : v) {
    std::vector<E> loads = loads_in(n.val);
    for (E g : n.guards)
      for (E l : loads_in(g)) loads.push_back(l);
    const std::vector<E> indices = loads_in(n.addr);
    loads.insert(loads.end(), indices.begin(), indices.end());
    for (E l : loads) {
      const LoadRef r = load_ref(l);
      if (!written.count(r.base)) all.push_back(bounded_access(r.slot, r.addr, size_of(l), false));
      else if (n.kind != Effect::Set || r.base != n.base || !(r.addr == n.addr) || size_of(l) != size_of(n.val)) refuse("a launch that reads cells it writes");
    }
    if (n.kind == Effect::Set && !injective(n)) refuse("several threads store to one cell");
    if (indices.empty()) all.push_back(bounded_access(n.slot, n.addr, size_of(n.val), true));  // else the histogram matcher finds bounds
  }
  return all;
}

}  // namespace gw::lift
