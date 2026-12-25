// Construction, simplification, substitution and printing of expressions.
#include <algorithm>
#include <bit>
#include <cstring>
#include <numeric>
#include <sstream>
#include <unordered_set>

#include "base/types.h"
#include "lift/expression.h"

namespace gw::lift {

// ---- hash consing ------------------------------------------------------------------------------------------------------------------------------

static uint64_t hash(uint64_t h, const Poly& p) {
  for (const auto& x : p.terms) h = hash_combine(hash_combine(h, x.first), uint64_t(x.second));
  return h;
}
static uint64_t hash(uint64_t h, const Step& n) {
  for (const uint64_t v : {uint64_t(n.loop), uint64_t(n.op), uint64_t(uintptr_t(n.x)), uint64_t(uintptr_t(n.y)), uint64_t(uintptr_t(n.guard)), uint64_t(n.counter)})
    h = hash_combine(h, v);
  h = hash(h, n.T);
  for (const Step& b : n.body) h = hash(h, b);
  return h;
}
bool identical(const Step& a, const Step& b) {
  return a.loop == b.loop && a.op == b.op && a.x == b.x && a.y == b.y && a.guard == b.guard && a.counter == b.counter && a.T == b.T &&
         std::equal(a.body.begin(), a.body.end(), b.body.begin(), b.body.end(), identical);
}
static bool identical(const Expr& a, const Expr& b) {  // operands are interned already
  return a.k == b.k && a.ty == b.ty && a.op == b.op && a.aux == b.aux && a.p == b.p && std::bit_cast<uint64_t>(a.c) == std::bit_cast<uint64_t>(b.c) && a.a == b.a &&
         std::equal(a.steps.begin(), a.steps.end(), b.steps.begin(), b.steps.end(), [](const Step& x, const Step& y) { return identical(x, y); });
}
E intern(Expr e) {
  if (++ctx->work > 3000000) throw Refusal("too much work");  // well under a second
  uint64_t h = hash_combine(uint64_t(e.k) << 32 | uint64_t(e.ty) << 24 | uint64_t(e.op), uint64_t(int64_t(e.aux)));
  h = hash_combine(hash(h, e.p), std::bit_cast<uint64_t>(e.c));
  for (E x : e.a) h = hash_combine(h, uint64_t(uintptr_t(x)));
  for (const Step& n : e.steps) h = hash(h, n);
  const auto [first, last] = ctx->table.equal_range(h);
  for (auto it = first; it != last; ++it)
    if (identical(*it->second, e)) return it->second;
  e.id = int(ctx->pool.size());
  if (e.id > 400000) throw Refusal("too many expressions");
  ctx->pool.push_back(std::move(e));
  const E p = &ctx->pool.back();
  ctx->table.emplace(h, p);
  return p;
}
Expr node(Kind k, Ty ty) {
  Expr e{};
  e.k = k;
  e.ty = ty;
  return e;
}

// ---- leaves and integers -----------------------------------------------------------------------------------------------------------------------

E make_unknown(Ty ty, const char* why) {
  Expr e = node(Kind::Unknown, ty);
  e.aux = ++ctx->unique;
  e.why = why;
  return intern(std::move(e));
}
E make_placeholder(Ty ty) {
  Expr e = node(Kind::Placeholder, ty);
  e.aux = ++ctx->unique;
  return intern(std::move(e));
}
E make_int(const Poly& p, Ty ty) {
  Expr e = node(Kind::Int, ty);
  const int bits = bits_of(ty);
  constexpr int64_t kLarge = int64_t(1) << 40;
  for (const auto& x : p.terms) {  // a value counts modulo 2^bits, and so do coefficients: replace large ones by the balanced representative
    int64_t c = x.second;
    if (bits < 64 && (c > kLarge || c < -kLarge)) c = sign_extended(c, bits);
    if (c) e.p.terms.push_back({x.first, c});
  }
  return intern(std::move(e));
}
E make_float(double value, Ty ty) {
  Expr e = node(Kind::FloatConst, ty);
  e.c = value;
  return intern(std::move(e));
}
E make_load(const Poly& address, Ty ty, int extension) {
  Expr e = node(Kind::Load, ty);
  e.p = address;
  e.aux = extension;
  return intern(std::move(e));
}
E make_int_to_float(const Poly& p, Ty ty) {
  if (p.is_constant()) return make_float(ty == Ty::F32 ? double(float(p.constant_term())) : double(p.constant_term()), ty);
  Expr e = node(Kind::IntToFloat, ty);
  e.p = p;
  return intern(std::move(e));
}
E make_true() { return intern(node(Kind::True, Ty::I1)); }
E make_false() { return intern(node(Kind::False, Ty::I1)); }
E make_raw_op(Op op, Ty ty, std::vector<E> a) {
  Expr e = node(Kind::Op, ty);
  e.op = op;
  e.a = std::move(a);
  return intern(std::move(e));
}

// Bounds of the number that stands for the value of e: some representative modulo 2^width, see Kind::Load and as_signed().
static Bounds atom_bounds(E e) {
  const int bits = bits_of(e->ty);
  const Bounds as_unsigned{0, (Int128(1) << bits) - 1}, as_signed{-(Int128(1) << (bits - 1)), (Int128(1) << (bits - 1)) - 1};
  if (e->k == Kind::Placeholder || e->k == Kind::Unknown) return {};
  if (e->k == Kind::Load) return e->aux == 1 || (e->aux == 0 && bits < 32) ? as_unsigned : as_signed;
  if (e->k == Kind::Select) {
    const Bounds a = range(poly_of(e->a[1])), b = range(poly_of(e->a[2]));
    return {std::min(a.lo, b.lo), std::max(a.hi, b.hi)};
  }
  if (e->k != Kind::Op || e->a.size() != 2) return as_signed;
  const Bounds a = range(poly_of(e->a[0])), b = range(poly_of(e->a[1]));
  switch (e->op) {
    case Op::IMin: return {std::min(a.lo, b.lo), std::min(a.hi, b.hi)};
    case Op::IMax: return {std::max(a.lo, b.lo), std::max(a.hi, b.hi)};
    case Op::IAnd: case Op::IOr: case Op::IXor: {
      if (a.lo < 0 || b.lo < 0 || !a.known() || !b.known()) return as_signed;
      if (e->op == Op::IAnd) return {0, std::min(as_signed.hi, std::min(a.hi, b.hi))};
      Int128 power = 1;
      while (power <= std::max(a.hi, b.hi)) power <<= 1;
      return power - 1 <= as_signed.hi ? Bounds{0, power - 1} : as_signed;
    }
    default: return as_signed;
  }
}
Poly poly_of(E e) {
  if (e->k == Kind::Int) return e->p;
  if (is_float(e->ty)) throw Refusal("a float where an integer is expected");
  if (const auto it = ctx->atoms.find(e); it != ctx->atoms.end()) return symbol(it->second);
  const Bounds b = [&] {
    const Unconditional everywhere;  // like the symbol itself
    return atom_bounds(e);
  }();
  const int s = new_symbol(SymbolKind::Atom, "", b.lo, b.hi);
  ctx->symbols[size_t(s)].name = "a" + std::to_string(s);
  ctx->symbols[size_t(s)].e = e;
  ctx->atoms.emplace(e, s);
  return symbol(s);
}

// ---- substitution and search ----------------------------------------------------------------------------------------------------------------------

Poly substitute(const Poly& p, Substitution& S) {
  Poly result;
  for (const auto& x : p.terms) {
    Poly product = constant(x.second);
    int divisions = 0;
    for (int i = 0; i < 4; i++) {
      const int s = factor(x.first, i);
      if (!s) break;
      if (const auto it = S.symbols.find(s); it != S.symbols.end()) {
        divisions += s == S.den_symbol;
        product = product * it->second;
        continue;
      }
      const Symbol info = symbol_info(s);  // a copy: new symbols move the table
      if (info.k != SymbolKind::Atom && info.k != SymbolKind::Quotient) {
        product = product * symbol(s);
        continue;
      }
      auto known = S.symbol_memo.find(s);
      if (known == S.symbol_memo.end()) {
        const Poly v = info.k == SymbolKind::Atom ? poly_of(substitute(info.e, S)) : floor_div(substitute(info.P, S), info.d);
        known = S.symbol_memo.emplace(s, v).first;
      }
      product = product * known->second;
    }
    for (; divisions > 0; divisions--)
      for (auto& y : product.terms) {
        S.fail |= y.second % S.den != 0;
        y.second /= S.den;
      }
    std::erase_if(product.terms, [](const auto& y) { return y.second == 0; });
    result = result + product;
  }
  return result;
}
Step substitute(const Step& n, Substitution& S) {
  Step r = n;
  if (n.x) r.x = substitute(n.x, S);
  if (n.y) r.y = substitute(n.y, S);
  if (n.guard) r.guard = substitute(n.guard, S);
  if (r.guard && r.guard->k == Kind::True) r.guard = nullptr;
  r.T = substitute(n.T, S);
  for (Step& b : r.body) b = substitute(b, S);
  return r;
}
static E substitute_inside(E e, Substitution& S) {
  switch (e->k) {
    case Kind::FloatConst: case Kind::True: case Kind::False: case Kind::Placeholder: case Kind::Unknown: return e;
    case Kind::Int: return make_int(substitute(e->p, S), e->ty);
    case Kind::Load: return make_load(substitute(e->p, S), e->ty, e->aux);
    case Kind::IntToFloat: return make_int_to_float(substitute(e->p, S), e->ty);
    case Kind::AtLeastZero: return make_ge0(substitute(e->p, S));
    case Kind::IsZero: return make_eq0(substitute(e->p, S));
    case Kind::FCmp: return make_fcmp(e->aux, substitute(e->a[0], S), substitute(e->a[1], S));
    case Kind::Not: return make_not(substitute(e->a[0], S));
    case Kind::Select: return make_select(substitute(e->a[0], S), substitute(e->a[1], S), substitute(e->a[2], S));
    case Kind::Op: {
      std::vector<E> a;
      for (E x : e->a) a.push_back(substitute(x, S));
      return make_op(e->op, e->ty, a);
    }
    case Kind::And: case Kind::Or: {
      E r = e->k == Kind::And ? make_true() : make_false();
      for (E x : e->a) r = e->k == Kind::And ? make_and(r, substitute(x, S)) : make_or(r, substitute(x, S));
      return r;
    }
    case Kind::Fold: {
      std::vector<Step> steps;
      for (const Step& x : e->steps) steps.push_back(substitute(x, S));
      return make_fold(substitute(e->a[0], S), steps);
    }
    case Kind::Recurrence: {
      const RecurrenceView v(e);
      std::vector<E> init, step, ph;
      for (int i = 0; i < v.states; i++) {
        init.push_back(substitute(v.init(i), S));
        step.push_back(substitute(v.step(i), S));
        ph.push_back(v.ph(i));
      }
      const E r = make_recurrence(e->aux, init, step, ph, v.t(), substitute(v.T(), S));
      return is_float(e->ty) || is_unknown(r) ? r : make_int(poly_of(r), e->ty);
    }
  }
  return e;
}
E substitute(E e, Substitution& S) {
  if (const auto it = S.memo.find(e); it != S.memo.end()) return it->second;
  const auto q = S.values.find(e);
  const E r = q != S.values.end() ? q->second : substitute_inside(e, S);
  S.memo[e] = r;
  return r;
}
E replace(E e, int s, const Poly& by) {
  Substitution S;
  S.symbols[s] = by;
  return substitute(e, S);
}
Poly replace(const Poly& p, int s, const Poly& by) {
  Substitution S;
  S.symbols[s] = by;
  return substitute(p, S);
}
Step replace(const Step& n, int s, const Poly& by) {
  Substitution S;
  S.symbols[s] = by;
  return substitute(n, S);
}
std::vector<Step> replace(const std::vector<Step>& v, int s, const Poly& by) {
  Substitution S;
  S.symbols[s] = by;
  std::vector<Step> r;
  for (const Step& n : v) r.push_back(substitute(n, S));
  return r;
}

namespace {
class Search {  // visits every node once
 public:
  Search(const SymbolTest& f, const ExprTest& g, const Search* outer = nullptr) : f_(f), g_(g), outer_(outer) {}
  bool in(const Poly& p) {
    for (const auto& x : p.terms)
      for (int i = 0; i < 4; i++) {
        const int s = factor(x.first, i);
        if (!s) break;
        if (!symbols_.insert(s).second) continue;
        if (f_(s)) return true;
        const Symbol& S = symbol_info(s);
        if (S.k == SymbolKind::Atom && in(S.e)) return true;
        if (S.k == SymbolKind::Quotient && in(S.P)) return true;
      }
    return false;
  }
  bool in(const Step& n) {
    return (n.x && in(n.x)) || (n.y && in(n.y)) || (n.guard && in(n.guard)) || in(n.T) || std::any_of(n.body.begin(), n.body.end(), [&](const Step& b) { return in(b); });
  }
  bool in(E e) {
    // Whatever an outer search has seen without success has nothing for this one either, because it looks for less.
    for (const Search* s = outer_; s; s = s->outer_) if (s->nodes_.contains(e)) return false;
    if (!nodes_.insert(e).second) return false;
    count_visit();
    if (g_(e)) return true;
    if (e->k == Kind::Recurrence) {  // its own placeholders are bound, not free
      const RecurrenceView r(e);
      const ExprTest inner = [&](E x) {
        for (int i = 0; i < r.states; i++)
          if (x == r.ph(i)) return false;
        return g_(x);
      };
      Search steps(f_, inner, this);
      for (int i = 0; i < r.states; i++)
        if (in(r.init(i)) || steps.in(r.step(i))) return true;
      return in(r.T());
    }
    return in(e->p) || std::any_of(e->a.begin(), e->a.end(), [&](E x) { return in(x); }) ||
           std::any_of(e->steps.begin(), e->steps.end(), [&](const Step& n) { return in(n); });
  }

 private:
  const SymbolTest& f_;
  const ExprTest& g_;
  const Search* outer_;
  std::unordered_set<E> nodes_;
  std::unordered_set<int> symbols_;
};
}  // namespace

bool uses(const Poly& p, const SymbolTest& f, const ExprTest& g) { return Search(f, g).in(p); }
bool uses(const Step& n, const SymbolTest& f, const ExprTest& g) { return Search(f, g).in(n); }
bool uses(E e, const SymbolTest& f, const ExprTest& g) { return Search(f, g).in(e); }

bool uses(E e, E what) { return uses(e, no_symbol, [what](E x) { return x == what; }); }
bool uses(const Step& n, E what) { return uses(n, no_symbol, [what](E x) { return x == what; }); }
bool uses(const Poly& p, int s) { return uses(p, [s](int x) { return x == s; }, no_expr); }

static ExprTest collect_loads(std::vector<E>& out) {
  return [&out](E x) {
    if (x->k == Kind::Load && std::find(out.begin(), out.end(), x) == out.end()) out.push_back(x);
    return false;
  };
}
std::vector<E> loads_in(E e) {
  std::vector<E> out;
  uses(e, no_symbol, collect_loads(out));
  return out;
}
std::vector<E> loads_in(const Poly& p) {
  std::vector<E> out;
  uses(p, no_symbol, collect_loads(out));
  return out;
}

// ---- printing -------------------------------------------------------------------------------------------------------------------------------------

const char* step_name(StepOp op) {
  static const char* const names[] = {"add",   "sub",  "fma",  "fnma", "mul",  "fmin", "fmax", "fminx", "fminc", "fmaxx",
                                      "fmaxc", "iadd", "imin", "imax", "umin", "umax", "iand", "ior",   "ixor"};
  return names[int(op)];
}
static const char* op_name(Op op) {
  static const char* const names[] = {"?",    "fadd", "fsub",  "fmul", "fdiv", "fneg", "fma",      "sqrt",      "approxsqrt", "rsqrt", "sin",  "cos",  "exp",
                                      "log",  "fabs", "fmin",  "fmax", "fcast", "ftos", "ftou",    "floatbits", "bitsfloat", "min",  "max",  "umin",
                                      "umax", "and",  "or",    "xor",  "shl",  "lshr", "ashr",     "sdiv",      "udiv",  "srem", "urem"};
  static_assert(std::size(names) == size_t(Op::IRemU) + 1);
  return names[int(op)];
}
// Printing stops after more nodes than anybody reads. Counted from the outermost call.
struct Printing {
  Printing() { if (!ctx->printing++) ctx->printed = 0; }
  ~Printing() { ctx->printing--; }
  static bool enough() { return ++ctx->printed > 1000; }
};
static std::string symbol_name(const Symbol& S) {
  if (S.k == SymbolKind::Atom) return to_string(S.e);
  if (S.k != SymbolKind::Quotient) return S.name;
  return "((" + to_string(S.P) + ")/" + std::to_string(S.d) + ")";  // not stored: names of quotients of quotients would double in length with every level
}
std::string to_string(const Poly& p) {
  const Printing scope;
  if (p.is_zero()) return "0";
  if (Printing::enough()) return "..";
  std::string s;
  for (size_t j = p.terms.size(); j-- > 0;) {
    const auto& x = p.terms[j];
    if (!s.empty()) s += x.second < 0 ? "" : "+";
    if (!x.first || (x.second != 1 && x.second != -1)) s += std::to_string(x.second) + (x.first ? "*" : "");
    else if (x.second == -1) s += "-";
    for (int i = 0; i < 4 && factor(x.first, i); i++) {
      s += (i ? "*" : "") + symbol_name(symbol_info(factor(x.first, i)));
    }
  }
  return s;
}
std::string to_string(const Step& n) {
  std::string s;
  if (n.loop) {
    s = "for " + symbol_info(n.counter).name + "<" + to_string(n.T) + "{";
    for (const Step& b : n.body) s += to_string(b) + ";";
    return s + "}";
  }
  if (n.guard) s = "if(" + to_string(n.guard) + ")";
  return s + step_name(n.op) + "(" + to_string(n.x) + (n.y ? ", " + to_string(n.y) : "") + ")";
}
static std::string list(const std::vector<E>& v, const char* separator) {
  std::string s = "(";
  for (size_t i = 0; i < v.size(); i++) s += (i ? separator : "") + to_string(v[i]);
  return s + ")";
}
std::string to_string(E e) {
  const Printing scope;
  if (Printing::enough()) return "..";
  switch (e->k) {
    case Kind::Int: return to_string(e->p);
    case Kind::FloatConst: {
      std::ostringstream o;
      o.precision(9);
      o << e->c;
      return o.str();
    }
    case Kind::Load: return std::string(is_float(e->ty) ? "f" : e->aux == 1 ? "u" : "i") + std::to_string(bits_of(e->ty)) + "[" + to_string(e->p) + "]";
    case Kind::IntToFloat: return "float(" + to_string(e->p) + ")";
    case Kind::True: return "true";
    case Kind::False: return "false";
    case Kind::AtLeastZero: return to_string(e->p) + ">=0";
    case Kind::IsZero: return to_string(e->p) + "==0";
    case Kind::Not: return "!(" + to_string(e->a[0]) + ")";
    case Kind::And: return list(e->a, " && ");
    case Kind::Or: return list(e->a, " || ");
    case Kind::FCmp: return "fcmp" + std::to_string(e->aux) + list(e->a, ",");
    case Kind::Select: return "(" + to_string(e->a[0]) + " ? " + to_string(e->a[1]) + " : " + to_string(e->a[2]) + ")";
    case Kind::Placeholder: return "ph" + std::to_string(e->aux);
    case Kind::Unknown: return std::string("unknown<") + (e->why ? e->why : "") + ">";
    case Kind::Op: return op_name(e->op) + list(e->a, ", ");
    case Kind::Fold: {
      std::string s = "acc<" + to_string(e->a[0]) + ">{";
      for (const Step& x : e->steps) s += to_string(x) + ";";
      return s + "}";
    }
    case Kind::Recurrence: {
      const RecurrenceView r(e);
      std::string s = "rec" + std::to_string(e->aux) + "<" + symbol_info(r.t()).name + "<" + to_string(r.T()) + ">{";
      for (int i = 0; i < r.states; i++) s += to_string(r.ph(i)) + ": " + to_string(r.init(i)) + " -> " + to_string(r.step(i)) + "; ";
      return s + "}";
    }
  }
  return "?";
}

}  // namespace gw::lift
