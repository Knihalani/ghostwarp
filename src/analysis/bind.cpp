// bind(): from expression trees to the flat tables of plan.h.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>

#include "analysis/expr.h"
#include "analysis/plan.h"

namespace gw::analysis {
namespace {

// A polynomial in values of the program: monomial (sorted value indices) -> coefficient. The normal form of everything that is uniform.
using Poly = std::map<std::vector<Ref>, int64_t>;

Poly constant(int64_t c) { return c ? Poly{{{}, c}} : Poly{}; }
bool is_constant(const Poly& p) { return p.empty() || (p.size() == 1 && p.begin()->first.empty()); }
int64_t constant_of(const Poly& p) { return p.empty() ? 0 : p.begin()->second; }
void accumulate(Poly* p, const Poly& q, int64_t scale = 1) {
  for (const auto& [m, c] : q) {
    int64_t& x = (*p)[m];
    x = int64_t(uint64_t(x) + uint64_t(c) * uint64_t(scale));
    if (x == 0) p->erase(m);
  }
}
Poly product(const Poly& a, const Poly& b) {
  Poly r;
  for (const auto& [ma, ca] : a)
    for (const auto& [mb, cb] : b) {
      std::vector<Ref> m = ma;
      m.insert(m.end(), mb.begin(), mb.end());
      std::sort(m.begin(), m.end());
      accumulate(&r, {{m, int64_t(uint64_t(ca) * uint64_t(cb))}});
    }
  return r;
}

// Compile-time counterpart of Linear.
struct Lin {
  Poly constant;
  Poly id[kIds];
  std::vector<std::pair<int, Poly>> vars;  // variable, coefficient; no duplicates, no zero coefficients
  std::vector<int> checks;                 // of the current guard

  bool uniform() const { return vars.empty() && std::all_of(id, id + kIds, [](const Poly& p) { return p.empty(); }); }
};

struct Overflow {};  // thrown and caught in this file: the footprint is too large for the tables

class Compiler {
 public:
  Compiler(const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared) : k_(k), nslots_(int(k.slots.size())), grid_(grid), block_(block), dyn_(dynamic_shared) {}

  Program run(const std::vector<const Access*>& accesses) {
    for (size_t i = 0; i < accesses.size(); i++) guard_of(accesses[i]->guard);
    // One guard at a time: its variables and checks must be contiguous.
    std::vector<PlannedAccess> planned(accesses.size());
    for (size_t g = 0; g < guard_trees_.size(); g++) {
      Guard guard;
      begin_phase();
      guard.early_begin = uint32_t(p_.variables.size());
      if (!(guard_trees_[g]->kind == Expr::Const && guard_trees_[g]->c >= 0)) guard.condition = int32_t(condition(*guard_trees_[g]));
      guard.early_end = uint32_t(p_.variables.size());
      begin_phase();
      guard.late_begin = guard.early_end;
      guard.check_begin = uint32_t(p_.checks.size());
      for (size_t i = 0; i < accesses.size(); i++)
        if (guard_index_[i] == int(g)) planned[i] = access(*accesses[i], uint16_t(g), guard.check_begin);
      guard.late_end = uint32_t(p_.variables.size());
      guard.check_end = uint32_t(p_.checks.size());
      p_.guards.push_back(guard);
    }
    p_.accesses = std::move(planned);
    for (const Linear& l : p_.linears)
      for (uint32_t i = l.first; i < l.first + l.ids; i++) p_.uses_split_ids |= p_.coefs[i].of >= kIdTid;
    for (const ValueOp& o : p_.ops) {
      if (o.code != ValueOp::SlotZext && o.code != ValueOp::SlotSext) continue;
      const uint16_t slot = uint16_t(o.imm);
      const uint16_t* const end = p_.keys + std::min(p_.nkeys, Program::kMaxKeys);
      if (std::find(static_cast<const uint16_t*>(p_.keys), end, slot) != end) continue;
      if (p_.nkeys < Program::kMaxKeys) p_.keys[p_.nkeys] = slot;
      p_.nkeys = std::min(p_.nkeys + 1, Program::kMaxKeys + 1);
    }
    p_.valid = p_.values.size() <= kMaxValues && p_.variables.size() <= kMaxVariables && p_.guards.size() <= kMaxGuards && p_.roots.size() <= kMaxRoots &&
               p_.accesses.size() <= kMaxAccesses && p_.linears.size() < 0xffff;
    return std::move(p_);
  }

 private:
  // ---- uniform values
  Ref new_value(int64_t initial) {
    if (p_.values.size() >= kMaxValues) throw Overflow{};
    p_.values.push_back(initial);
    return Ref(p_.values.size() - 1);
  }
  Ref constant_ref(int64_t c) {
    const auto [it, fresh] = constants_.try_emplace(c, 0);
    if (fresh) it->second = new_value(c);
    return it->second;
  }
  // The result of an op as an atom of polynomials. Equal ops give the same atom.
  Ref op(ValueOp o) {
    const auto key = std::make_tuple(int(o.code), int(o.bits), int(o.a), int(o.b), o.imm);
    const auto [it, fresh] = ops_.try_emplace(key, 0);
    if (fresh) {
      o.dst = it->second = new_value(0);
      p_.ops.push_back(o);
    }
    return it->second;
  }
  static Poly atom(Ref r) { return {{{r}, 1}}; }
  // The value of a polynomial.
  Ref emit(const Poly& p) {
    if (is_constant(p)) return constant_ref(constant_of(p));
    if (p.size() == 1 && p.begin()->second == 1 && p.begin()->first.size() == 1) return p.begin()->first[0];
    const auto [it, fresh] = polys_.try_emplace(p, 0);
    if (!fresh) return it->second;
    Ref sum = 0;
    bool first = true;
    for (const auto& [m, c] : p) {
      if (m.empty()) { sum = constant_ref(c); first = false; continue; }  // the constant monomial sorts first
      Ref x = m[0];
      for (size_t i = 1; i < m.size(); i++) x = op({ValueOp::Product, 64, 0, x, m[i], 0});
      if (first && c == 1) sum = x;
      else sum = op({ValueOp::AddScaled, 64, 0, first ? constant_ref(0) : sum, x, c});
      first = false;
    }
    return polys_[p] = sum;
  }

  // ---- linears
  Lin add(Lin a, const Lin& b, const Poly& scale) {
    accumulate(&a.constant, product(b.constant, scale));
    for (int i = 0; i < kIds; i++) accumulate(&a.id[i], product(b.id[i], scale));
    for (const auto& [v, c] : b.vars) {
      const Poly add = product(c, scale);
      const auto it = std::find_if(a.vars.begin(), a.vars.end(), [v = v](const auto& x) { return x.first == v; });
      if (it == a.vars.end()) a.vars.emplace_back(v, add);
      else accumulate(&it->second, add);
    }
    std::erase_if(a.vars, [](const auto& x) { return x.second.empty(); });
    for (int c : b.checks)
      if (std::find(a.checks.begin(), a.checks.end(), c) == a.checks.end()) a.checks.push_back(c);
    return a;
  }
  Lin single_variable(int v, std::vector<int> checks) {
    Lin l;
    l.vars.emplace_back(v, constant(1));
    l.checks = std::move(checks);
    return l;
  }
  // tid*X + block*(ntid*X) = gid*X
  void join_ids(Lin* l) const {
    for (int a = 0; a < 3; a++) {
      Poly &t = l->id[kIdTid + a], &b = l->id[kIdBlock + a];
      if (t.empty() || b != product(t, constant(block_[a]))) continue;
      accumulate(&l->id[kIdGid + a], t);
      t.clear();
      b.clear();
    }
  }
  uint16_t emit(Lin l) {
    join_ids(&l);
    Linear out;
    out.constant = emit(l.constant);
    std::vector<Coef> coefs;
    for (int i = 0; i < kIds; i++)
      if (!l.id[i].empty()) { coefs.push_back({emit(l.id[i]), uint16_t(i)}); out.ids++; }
    for (const auto& [v, c] : l.vars) { coefs.push_back({emit(c), uint16_t(v)}); out.vars++; }
    for (size_t i = 0; i < p_.linears.size(); i++) {  // equal linears are evaluated once
      const Linear& o = p_.linears[i];
      if (o.constant == out.constant && o.ids == out.ids && o.vars == out.vars &&
          std::equal(coefs.begin(), coefs.end(), p_.coefs.begin() + o.first, [](const Coef& x, const Coef& y) { return x.value == y.value && x.of == y.of; }))
        return uint16_t(i);
    }
    out.first = uint32_t(p_.coefs.size());
    p_.coefs.insert(p_.coefs.end(), coefs.begin(), coefs.end());
    p_.linears.push_back(out);
    if (p_.linears.size() >= 0xffff) throw Overflow{};
    return uint16_t(p_.linears.size() - 1);
  }
  // Interval over all threads of the launch if that is known now.
  Interval bounds(const Lin& l) const {
    if (!is_constant(l.constant)) return {};
    Interval r{constant_of(l.constant), constant_of(l.constant), true};
    for (int i = 0; i < kIds; i++) {
      if (l.id[i].empty()) continue;
      const int a = i % 3;
      const uint64_t extent = i < kIdTid ? uint64_t(grid_[a]) * block_[a] : i < kIdBlock ? block_[a] : grid_[a];
      if (!is_constant(l.id[i]) || extent == 0) return {};
      const int64_t c = constant_of(l.id[i]);
      r = analysis::add(r, mul({c, c, true}, {0, int64_t(extent) - 1, true}));
    }
    for (const auto& [v, c] : l.vars) {
      if (!is_constant(c)) return {};
      r = analysis::add(r, mul({constant_of(c), constant_of(c), true}, variable_bounds_[size_t(v)]));
    }
    return r;
  }

  // ---- variables. Those of equal trees are shared inside a phase: x - x is 0, and the terms of a counter merge.
  void begin_phase() { phase_vars_.clear(); }
  Lin variable(const Expr& tree, Variable v, const Interval& known, std::vector<int> checks) {
    if (p_.variables.size() >= kMaxVariables) throw Overflow{};
    p_.variables.push_back(v);
    variable_bounds_.push_back(known);
    const int index = int(p_.variables.size()) - 1;
    phase_vars_.push_back({tree, index, checks});
    return single_variable(index, std::move(checks));
  }
  const Lin* cached(const Expr& tree) {
    for (const PhaseVar& v : phase_vars_)
      if (equal(v.tree, tree)) return &(scratch_ = single_variable(v.index, v.checks));
    return nullptr;
  }

  // ---- expressions
  Lin compile(const Expr& e) {
    Lin l;
    switch (e.kind) {
      case Expr::Const: l.constant = constant(e.c); return l;
      case Expr::Sym: return symbol(e);
      case Expr::Unknown: return variable(e, {Variable::Unbounded}, {}, {});
      case Expr::Add: {
        for (const Expr& x : e.s) l = add(std::move(l), compile(x), constant(1));
        join_ids(&l);
        return remainders(std::move(l));
      }
      case Expr::Mul: {
        l = compile(e.s[0]);
        for (size_t i = 1; i < e.s.size(); i++) {
          Lin r = compile(e.s[i]);
          if (l.uniform()) std::swap(l, r);
          if (r.uniform()) { Lin s; s.checks = r.checks; l = add(std::move(s), l, r.constant); }
          else {
            Expr tree = e;  // the cache key for the product of the first i+1 factors
            tree.s.resize(i + 1);
            if (const Lin* c = cached(tree)) { l = *c; continue; }
            std::vector<int> checks = l.checks;
            checks.insert(checks.end(), r.checks.begin(), r.checks.end());
            Variable v{Variable::Product};
            v.a = emit(l);
            v.b = emit(r);
            l = variable(tree, v, mul(bounds(l), bounds(r)), std::move(checks));
          }
        }
        return l;
      }
      case Expr::Loop: {
        const Lin start = compile(e.s[0]), step = compile(e.s[1]);
        Expr counter = e;
        counter.s[0] = Expr::constant(0);
        counter.s[1] = Expr::constant(1);
        Lin k;
        if (const Lin* c = cached(counter)) k = *c;
        else {
          const Lin last = compile(e.s[2]);
          Variable v{Variable::Counter};
          v.a = emit(last);
          v.even = last.uniform();
          v.lo = e.c;
          Interval known = bounds(last);
          if (known.ok) known = {0, std::max<int64_t>(known.hi, 0), true};
          k = variable(counter, v, known, last.checks);
        }
        if (step.uniform()) return add(start, k, step.constant);
        std::vector<int> checks = k.checks;
        checks.insert(checks.end(), step.checks.begin(), step.checks.end());
        Variable v{Variable::Product};
        v.a = emit(k);
        v.b = emit(step);
        return add(start, variable(e, v, mul(bounds(k), bounds(step)), std::move(checks)), constant(1));
      }
      case Expr::SExt:
      case Expr::ZExt:
      case Expr::Trunc: return cast(e);
      case Expr::SMax:
      case Expr::SMin:
      case Expr::UMax:
      case Expr::UMin: {
        l = compile(e.s[0]);
        for (size_t i = 1; i < e.s.size(); i++) l = binary(e, i, Variable::MinMax, std::move(l), compile(e.s[i]));
        return l;
      }
      case Expr::UDiv:
      case Expr::SDiv: return binary(e, 1, Variable::Quotient, compile(e.s[0]), compile(e.s[1]));
    }
    return variable(e, {Variable::Unbounded}, {}, {});
  }

  Lin symbol(const Expr& e) {
    Lin l;
    if (e.c >= 0 && e.c < nslots_) {
      const Slot& s = k_.slots[size_t(e.c)];
      l.constant = atom(op({ValueOp::SlotZext, uint8_t(8 * s.size), 0, 0, 0, e.c}));
      return l;
    }
    const int s = int(e.c) - nslots_, a = s % 3;
    if (e.c < 0 || s > kDynShared) return variable(e, {Variable::Unbounded}, {}, {});
    if (s == kDynShared) { l.constant = constant(dyn_); return l; }
    if (s >= kGid) { l.id[kIdGid + a] = constant(1); return l; }
    if (s >= kNctaid) {
      if (grid_[a]) l.constant = constant(grid_[a]);
      else l.constant = atom(op({ValueOp::Grid, 64, 0, 0, 0, a}));
      return l;
    }
    if (s >= kNtid) { l.constant = constant(block_[a]); return l; }
    // With one thread per block, or one block, a coordinate is the global id or zero.
    if (s >= kCtaid) {
      if (grid_[a] != 1) l.id[(block_[a] == 1 ? kIdGid : kIdBlock) + a] = constant(1);
      return l;
    }
    if (block_[a] != 1) l.id[(grid_[a] == 1 ? kIdGid : kIdTid) + a] = constant(1);
    return l;
  }

  Lin cast(const Expr& e) {
    Lin in = e.s[0].kind == Expr::Unknown ? Lin{} : compile(e.s[0]);
    const Expr::Kind kind = e.kind == Expr::SExt ? Expr::SExt : Expr::ZExt;
    if (e.s[0].kind == Expr::Unknown) {  // some narrow value
      if (const Lin* c = cached(e)) return *c;
      const Interval all = cast_range(kind, e.bits, {});
      Variable v{Variable::Range};
      v.lo = all.lo;
      v.hi = all.hi;
      return variable(e, v, all, {});
    }
    if (e.bits >= 64) return in;
    if (in.uniform()) {
      // The only value of a 32-bit slot that anybody wants is its signed one: load it that way.
      const Expr& x = e.s[0];
      if (x.kind == Expr::Sym && x.c < nslots_ && k_.slots[size_t(x.c)].size * 8 == e.bits) {
        in.constant = atom(op({kind == Expr::SExt ? ValueOp::SlotSext : ValueOp::SlotZext, e.bits, 0, 0, 0, x.c}));
        return in;
      }
      if (is_constant(in.constant)) in.constant = constant(cast_range(kind, e.bits, {constant_of(in.constant), constant_of(in.constant), true}).lo);
      else in.constant = atom(op({kind == Expr::SExt ? ValueOp::SExt : ValueOp::ZExt, e.bits, 0, emit(in.constant), 0, 0}));
      return in;
    }
    const Interval known = bounds(in);
    if (known.ok) {
      const Interval c = cast_range(kind, e.bits, known);
      if (c.lo == known.lo && c.hi == known.hi) return in;  // fits, whatever the arguments are
    }
    if (e.bits >= 32) {  // an index: it is linear unless it wraps, which is checked per launch
      in.checks.push_back(int(p_.checks.size()));
      const uint16_t linear = emit(in);
      p_.checks.push_back({linear, kind, e.bits});
      return in;
    }
    if (const Lin* c = cached(e)) return *c;  // x & 7 and the like wrap on purpose
    Variable v{Variable::Cast, kind, e.bits};
    v.a = emit(in);
    return variable(e, v, cast_range(kind, e.bits, known), in.checks);
  }

  // Operand i of e joins the operands before it, already combined in `a`.
  Lin binary(const Expr& e, size_t i, Variable::Kind kind, Lin a, Lin b) {
    std::vector<int> checks = a.checks;
    checks.insert(checks.end(), b.checks.begin(), b.checks.end());
    const bool divides = kind == Variable::Quotient;
    if (a.uniform() && b.uniform()) {
      Lin l;
      l.checks = std::move(checks);
      if (is_constant(a.constant) && is_constant(b.constant)) {
        const Interval x{constant_of(a.constant), constant_of(a.constant), true}, y{constant_of(b.constant), constant_of(b.constant), true};
        const Interval r = divides ? div_range(e.kind, x, y) : min_max_range(e.kind, x, y);
        if (r.ok) { l.constant = constant(r.lo); return l; }
      }
      static constexpr ValueOp::Code kCodes[] = {ValueOp::SMax, ValueOp::SMin, ValueOp::UMax, ValueOp::UMin, ValueOp::UDiv, ValueOp::SDiv};
      const ValueOp::Code code = kCodes[e.kind - Expr::SMax];
      l.constant = atom(op({code, 64, 0, emit(a.constant), emit(b.constant), 0}));
      return l;
    }
    Expr tree = e;
    if (!divides) tree.s.resize(i + 1);
    if (const Lin* c = cached(tree)) return *c;
    const Interval known = divides ? div_range(e.kind, bounds(a), bounds(b)) : min_max_range(e.kind, bounds(a), bounds(b));
    Variable v{kind, e.kind};
    v.a = emit(a);
    v.b = emit(b);
    Lin l = variable(tree, v, known, std::move(checks));
    if (divides) quotients_[l.vars[0].first] = std::make_shared<std::pair<Lin, Lin>>(std::move(a), std::move(b));
    return l;
  }

  // l contains s*x - s*d*(x/d): replace it by s*(x % d), whose interval is much smaller.
  Lin remainders(Lin l) {
    for (size_t i = 0; i < l.vars.size(); i++) {
      const auto q = quotients_.find(l.vars[i].first);
      if (q == quotients_.end() || !q->second->second.uniform()) continue;
      const Lin x = q->second->first;
      const Poly d = q->second->second.constant, c = l.vars[i].second;
      int64_t scale = 0;
      if (is_constant(d) && is_constant(c)) {
        if (constant_of(d) > 0 && constant_of(c) % constant_of(d) == 0) scale = -(constant_of(c) / constant_of(d));
      } else {
        for (int64_t s = 1; s <= 64 && !scale; s *= 2)
          if (c == product(d, constant(-s))) scale = s;
      }
      if (scale == 0) continue;
      Lin rest = l;
      rest.vars.erase(rest.vars.begin() + long(i));
      const size_t size = weight(rest);
      rest = add(std::move(rest), x, constant(-scale));
      if (weight(rest) >= size) continue;  // x itself is not there
      Variable v = p_.variables[size_t(q->first)];
      v.kind = Variable::Remainder;
      const Interval xb = bounds(x), db = bounds(q->second->second);
      Interval known;
      if (xb.ok && db.ok && xb.lo >= 0 && db.lo > 0) known = {0, std::min(xb.hi, db.hi - 1), true};
      Expr tree;  // equal to no other
      return remainders(add(std::move(rest), variable(tree, v, known, x.checks), constant(scale)));
    }
    return l;
  }
  static size_t weight(const Lin& l) {
    size_t n = l.vars.size();
    for (const Poly& p : l.id) n += p.size();
    return n;
  }

  // ---- conditions
  uint32_t new_condition(Condition c) { p_.conditions.push_back(c); return uint32_t(p_.conditions.size() - 1); }
  uint32_t group(Condition::Kind kind, const std::vector<uint32_t>& children) {
    Condition c{kind};
    c.first = uint32_t(p_.children.size());
    c.count = uint32_t(children.size());
    p_.children.insert(p_.children.end(), children.begin(), children.end());
    return new_condition(c);
  }
  uint32_t atom_condition(const Lin& l) {
    Condition c{Condition::Atom};
    c.linear = emit(l);
    return new_condition(c);
  }
  uint32_t condition(const Expr& e) {
    if (e.kind == Expr::Unknown) return new_condition({Condition::Maybe});
    if (e.kind == Expr::SMin || e.kind == Expr::SMax) {
      std::vector<uint32_t> children;
      for (const Expr& x : e.s) children.push_back(condition(x));
      return group(e.kind == Expr::SMin ? Condition::And : Condition::Or, children);
    }
    if (const int32_t c = unsigned_condition(e); c >= 0) return uint32_t(c);
    // A comparison of values that may wrap says something only if they do not.
    const Lin l = compile(e);
    uint32_t c = atom_condition(l);
    for (int i : l.checks) {
      const Check check = p_.checks[size_t(i)];
      Condition fits{Condition::Fits, check.bits, check.cast == Expr::SExt, check.linear};
      fits.first = uint32_t(p_.children.size());
      p_.children.push_back(c);
      c = new_condition(fits);
    }
    return c;
  }
  // limit - zext(x) >= 0, or zext(x) - limit - 1 >= 0, where x may be negative: how compilers write 0 <= x && x <= limit.
  int32_t unsigned_condition(const Expr& e) {
    if (e.kind != Expr::Add) return -1;
    for (size_t i = 0; i < e.s.size(); i++) {
      Expr narrow;
      const int64_t sign = split_constant(e.s[i], &narrow);
      if (narrow.kind != Expr::ZExt || narrow.bits > 32 || (sign != 1 && sign != -1) || narrow.s[0].kind == Expr::Unknown) continue;
      const Lin x = compile(narrow.s[0]);
      const Interval known = bounds(x);
      if (x.uniform() || (known.ok && known.lo >= 0)) continue;  // an ordinary comparison
      Lin rest;                                                  // e = rest + sign * zext(x)
      for (size_t j = 0; j < e.s.size(); j++)
        if (j != i) rest = add(std::move(rest), compile(e.s[j]), constant(1));
      if (!rest.checks.empty() || !x.checks.empty()) continue;
      Lin limit = rest;
      if (sign == 1) { Lin one; one.constant = constant(-1); limit = add(one, rest, constant(-1)); }
      Lin minus_one;
      minus_one.constant = constant(-1);
      std::vector<uint32_t> children;
      if (sign < 0) children = {atom_condition(x), atom_condition(add(rest, x, constant(-1)))};
      else children = {atom_condition(add(minus_one, x, constant(-1))), atom_condition(add(rest, x, constant(1)))};
      const uint32_t inner = group(sign < 0 ? Condition::And : Condition::Or, children);
      Condition c{Condition::Unsigned, narrow.bits, false, emit(x), emit(limit)};
      c.first = uint32_t(p_.children.size());
      p_.children.push_back(inner);
      return int32_t(new_condition(c));
    }
    return -1;
  }

  // ---- accesses
  void guard_of(const Expr& tree) {
    for (size_t g = 0; g < guard_trees_.size(); g++)
      if (same_guard(*guard_trees_[g], tree)) { guard_index_.push_back(int(g)); return; }
    guard_index_.push_back(int(guard_trees_.size()));
    guard_trees_.push_back(&tree);
  }
  // Like equal(), but two "maybe"s in the same place do not keep guards apart: both only say that the access need not happen.
  static bool same_guard(const Expr& a, const Expr& b) {
    if (a.kind == Expr::Unknown && b.kind == Expr::Unknown) return true;
    if (a.kind != b.kind || a.c != b.c || a.bits != b.bits || a.s.size() != b.s.size()) return false;
    for (size_t i = 0; i < a.s.size(); i++)
      if (!same_guard(a.s[i], b.s[i])) return false;
    return true;
  }
  PlannedAccess access(const Access& a, uint16_t guard, uint32_t first_check) {
    PlannedAccess out;
    const Lin l = compile(a.offset);
    out.linear = emit(l);
    out.guard = guard;
    out.root = root(a);
    out.op = a.op;
    out.mode = a.mode;
    out.commutes = a.commutes;
    out.width = a.width;
    for (int c : l.checks) out.checks |= uint64_t(1) << std::min<uint32_t>(uint32_t(c) - first_check, 63);
    out.whole_loops = true;
    std::vector<int64_t> loops;
    for (const auto& [v, c] : l.vars) {
      const Variable& x = p_.variables[size_t(v)];
      if (x.kind != Variable::Counter || !x.even || std::find(loops.begin(), loops.end(), x.lo) != loops.end()) out.whole_loops = false;
      loops.push_back(x.lo);
    }
    return out;
  }
  uint16_t root(const Access& a) {
    for (size_t i = 0; i < p_.roots.size(); i++)
      if (p_.roots[i].slot == a.slot && p_.roots[i].global == a.global) return uint16_t(i);
    p_.roots.push_back({a.slot, a.global});
    return uint16_t(p_.roots.size() - 1);
  }

  const KernelInfo& k_;
  const int nslots_;
  const Dim3 grid_, block_;
  const uint32_t dyn_;
  Program p_;
  std::map<int64_t, Ref> constants_;
  std::map<std::tuple<int, int, int, int, int64_t>, Ref> ops_;
  std::map<Poly, Ref> polys_;
  std::vector<Interval> variable_bounds_;                              // over all threads and all arguments, if known
  struct PhaseVar { Expr tree; int index; std::vector<int> checks; };
  std::vector<PhaseVar> phase_vars_;
  Lin scratch_;
  std::map<int, std::shared_ptr<std::pair<Lin, Lin>>> quotients_;      // variable -> dividend, divisor
  std::vector<const Expr*> guard_trees_;
  std::vector<int> guard_index_;                                       // per access
};

// ---- cost -----------------------------------------------------------------------------------------------------------------------------------

// Postfix code for the value of a cost expression in an average thread. Products and sums of averages are not averages of products and sums; for the cost
// of loops whose trip count is linear in a thread id they are.
class CostCompiler {
 public:
  CostCompiler(const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dyn) : k_(k), nslots_(int(k.slots.size())), grid_(grid), block_(block), dyn_(dyn) {}
  std::vector<CostOp> run(const Expr& e) {
    push(e);
    if (unknown_ || deepest_ > int(kMaxCostStack)) ops_.clear();
    return std::move(ops_);
  }

 private:
  void emit(CostOp o) {
    const bool binary = o.code >= CostOp::Add && o.code <= CostOp::Div;
    const size_t n = ops_.size();
    if (binary && n >= 2 && ops_[n - 1].code == CostOp::Const && ops_[n - 2].code == CostOp::Const) {
      const double a = ops_[n - 2].imm, b = ops_[n - 1].imm;
      ops_.resize(n - 2);
      depth_ -= 2;
      return number(o.code == CostOp::Add ? a + b : o.code == CostOp::Mul ? a * b : o.code == CostOp::Max ? std::max(a, b) : o.code == CostOp::Min ? std::min(a, b) : b ? std::trunc(a / b) : 0);
    }
    ops_.push_back(o);
    depth_ += binary ? -1 : o.code == CostOp::Low ? 0 : 1;
    deepest_ = std::max(deepest_, depth_);
  }
  void number(double v) { emit({CostOp::Const, 64, false, 0, v}); }
  void average(int axis, double scale) {  // (grid * scale - 1) / 2
    if (grid_[axis]) return number((double(grid_[axis]) * scale - 1) * 0.5);
    emit({CostOp::Grid, 64, false, uint32_t(axis), 0});
    number(scale * 0.5);
    emit({CostOp::Mul});
    number(-0.5);
    emit({CostOp::Add});
  }
  void fold(const Expr& e, CostOp::Code code) {
    push(e.s[0]);
    for (size_t i = 1; i < e.s.size(); i++) { push(e.s[i]); emit({code}); }
  }
  void push(const Expr& e) {
    switch (e.kind) {
      case Expr::Const: return number(double(e.c));
      case Expr::Unknown: unknown_ = true; return number(0);
      case Expr::Sym: {
        const int s = int(e.c) - nslots_, a = s % 3;
        if (s < 0) return emit({CostOp::Slot, uint8_t(8 * k_.slots[size_t(e.c)].size), false, uint32_t(e.c), 0});
        if (s < kCtaid) return number((block_[a] - 1) * 0.5);
        if (s < kNtid) return average(a, 1);
        if (s < kNctaid) return number(block_[a]);
        if (s < kGid) return grid_[a] ? number(grid_[a]) : emit({CostOp::Grid, 64, false, uint32_t(a), 0});
        if (s < kDynShared) return average(a, block_[a]);
        return number(dyn_);
      }
      case Expr::Add: return fold(e, CostOp::Add);
      case Expr::Mul: return fold(e, CostOp::Mul);
      case Expr::Loop:
        push(e.s[0]);
        push(e.s[1]);
        push(e.s[2]);
        emit({CostOp::Mul});
        number(0.5);
        emit({CostOp::Mul});
        return emit({CostOp::Add});
      case Expr::SExt:
      case Expr::ZExt:
      case Expr::Trunc:
        if (e.s[0].kind == Expr::Sym && e.s[0].c < nslots_ && e.kind == Expr::SExt) return emit({CostOp::Slot, e.bits, true, uint32_t(e.s[0].c), 0});
        push(e.s[0]);
        if (e.bits < 32) emit({CostOp::Low, e.bits, e.kind == Expr::SExt});
        return;
      case Expr::SMax:
      case Expr::UMax: return fold(e, CostOp::Max);
      case Expr::SMin:
      case Expr::UMin: return fold(e, CostOp::Min);
      case Expr::UDiv:
      case Expr::SDiv: return fold(e, CostOp::Div);
    }
  }

  const KernelInfo& k_;
  const int nslots_;
  const Dim3 grid_, block_;
  const uint32_t dyn_;
  std::vector<CostOp> ops_;
  bool unknown_ = false;
  int depth_ = 0, deepest_ = 0;
};

}  // namespace

// Joins reads and writes that every thread does side by side: x[4*i], x[4*i+1], ... become one wide access.
static std::vector<Access> coalesce(const std::vector<Access>& in, int nslots) {
  const ExprBuilder build(nslots);
  struct Group { Access access; Expr rest; int64_t begin; };
  std::vector<Group> groups;
  for (const Access& a : in) {
    int64_t c = 0;
    for (const Expr& t : terms_of(a.offset))
      if (t.kind == Expr::Const) c = t.c;
    groups.push_back({a, build.add(a.offset, Expr::constant(-c)), c});
  }
  std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.begin < b.begin; });
  std::vector<Group> out;
  for (Group& g : groups) {
    const Access& a = g.access;
    const auto fits = [&](const Group& o) {
      const Access& b = o.access;
      return a.mode != Mode::Atomic && a.mode == b.mode && a.slot == b.slot && a.global == b.global && g.begin <= o.begin + int64_t(b.width) &&
             equal(g.rest, o.rest) && equal(a.guard, b.guard);
    };
    const auto it = std::find_if(out.begin(), out.end(), fits);
    if (it == out.end()) out.push_back(std::move(g));
    else it->access.width = uint32_t(std::max<int64_t>(it->begin + it->access.width, g.begin + a.width) - it->begin);
  }
  std::vector<Access> r;
  for (Group& g : out) r.push_back(std::move(g.access));
  return r;
}

Program compile_accesses(const std::vector<const Access*>& accesses, const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared) {
  try {
    return Compiler(k, grid, block, dynamic_shared).run(accesses);
  } catch (const Overflow&) {
    return {};
  }
}

// Records from the disk cache may belong to a different kernel than they claim: every index is checked here, once, and nowhere else.
static bool fits(const Expr& e, int symbols) {
  if (e.kind == Expr::Sym && (e.c < 0 || e.c >= symbols)) return false;
  return std::all_of(e.s.begin(), e.s.end(), [&](const Expr& x) { return fits(x, symbols); });
}
static bool fits(const Footprint& f, const KernelInfo& k) {
  const int symbols = int(k.slots.size()) + kLaunchSymbols;
  return std::all_of(f.accesses.begin(), f.accesses.end(), [&](const Access& a) {
    return (a.slot < 0) != (a.global < 0) && a.slot < int(k.slots.size()) && a.global < int(k.globals.size()) && fits(a.offset, symbols) && fits(a.guard, symbols);
  });
}

std::shared_ptr<const FootprintPlan> bind(const Footprint& f, const Expr& cost, const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared) {
  static std::atomic<uint64_t> next_id{1};
  auto p = std::make_shared<FootprintPlan>();
  p->id = next_id.fetch_add(1, std::memory_order_relaxed);
  p->grid = grid;
  p->block = block;
  p->never_free = k.may_spin || k.host_visible_effects;
  p->cost = CostCompiler(k, grid, block, dynamic_shared).run(fits(cost, int(k.slots.size()) + kLaunchSymbols) ? cost : Expr{});
  for (const Slot& s : k.slots) {  // sorted by variable and offset
    if (s.source != Slot::Const) continue;
    if (!p->const_reads.empty() && p->const_reads.back().global == s.index && p->const_reads.back().hi >= s.offset)
      p->const_reads.back().hi = std::max(p->const_reads.back().hi, s.offset + s.size);
    else p->const_reads.push_back({s.index, s.offset, s.offset + s.size});
  }
  if (!f.known || !fits(f, k)) return p;
  std::vector<Access> fewer;
  if (f.accesses.size() > 32) fewer = coalesce(f.accesses, int(k.slots.size()));  // unrolled loops
  std::vector<const Access*> all, writes;
  for (const Access& a : fewer.empty() ? f.accesses : fewer) {
    all.push_back(&a);
    if (a.mode != Mode::Read) writes.push_back(&a);
  }
  p->all = compile_accesses(all, k, grid, block, dynamic_shared);
  p->writes = compile_accesses(writes, k, grid, block, dynamic_shared);
  p->known = p->all.valid && p->writes.valid;
  return p;
}

}  // namespace gw::analysis
