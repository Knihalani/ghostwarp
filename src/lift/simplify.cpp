// The simplifying constructors of conditions and operations. Rule for every rewrite: the value of the expression keeps its bits, for all inputs.
#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
#include <tuple>

#include "lift/expression.h"

namespace gw::lift {

// ---- conditions -----------------------------------------------------------------------------------------------------------------------------------

void conjuncts(E e, std::vector<E>& out) {
  if (e->k == Kind::And)
    for (E x : e->a) conjuncts(x, out);
  else if (e->k != Kind::True) out.push_back(e);
}
// And or Or of any number of operands: sorted, without repetitions, and decided if an operand meets its negation.
static E junction(Kind k, std::vector<E> v) {
  const auto by_id = [](E a, E b) { return a->id < b->id; };
  std::sort(v.begin(), v.end(), by_id);
  v.erase(std::unique(v.begin(), v.end()), v.end());
  if (v.empty()) return k == Kind::And ? make_true() : make_false();
  if (v.size() == 1) return v[0];
  for (E x : v)
    if (std::find(v.begin(), v.end(), make_not(x)) != v.end()) return k == Kind::And ? make_false() : make_true();
  Expr e = node(k, Ty::I1);
  e.a = std::move(v);
  return intern(std::move(e));
}
static E join(Kind k, E a, E b) {
  const Kind absorbing = k == Kind::And ? Kind::False : Kind::True, neutral = k == Kind::And ? Kind::True : Kind::False;
  std::vector<E> v;
  for (E x : {a, b}) {
    if (x->k == absorbing) return x;
    if (x->k == k) v.insert(v.end(), x->a.begin(), x->a.end());
    else if (x->k != neutral) v.push_back(x);
  }
  if (is_unknown(a) || is_unknown(b)) return is_unknown(a) ? a : b;
  return junction(k, std::move(v));
}
E make_and(E a, E b) { return join(Kind::And, a, b); }
E make_or(E a, E b) { return join(Kind::Or, a, b); }
E make_not(E e) {
  switch (e->k) {
    case Kind::True: return make_false();
    case Kind::False: return make_true();
    case Kind::Unknown: return e;
    case Kind::Not: return e->a[0];
    case Kind::AtLeastZero: {
      const Exact exact;
      const Poly p = -e->p - constant(1);
      exact.check();
      return make_ge0(p);
    }
    case Kind::And: case Kind::Or: {
      Expr r = node(e->k == Kind::And ? Kind::Or : Kind::And, Ty::I1);
      for (E x : e->a) r.a.push_back(make_not(x));
      std::sort(r.a.begin(), r.a.end(), [](E a, E b) { return a->id < b->id; });
      return intern(std::move(r));
    }
    default: {
      Expr r = node(Kind::Not, Ty::I1);
      r.a = {e};
      return intern(std::move(r));
    }
  }
}

// Finds a term c * s of p, where s stands for a select, or with `extremes` for a minimum or maximum, and p is linear in s. rest = p - c * s.
struct SplitTerm {
  E e = nullptr;
  int64_t c = 0;
  Poly rest;
};
static SplitTerm splittable_term(const Poly& p, bool extremes) {
  for (const auto& x : p.terms) {
    if (degree(x.first) != 1) continue;
    const int s = factor(x.first, 0);
    const Symbol& S = symbol_info(s);
    if (S.k != SymbolKind::Atom) continue;
    const bool extreme = S.e->k == Kind::Op && (S.e->op == Op::IMin || S.e->op == Op::IMax) && (x.second == 1 || x.second == -1);
    bool linear;
    if (S.e->k != Kind::Select && !(extremes && extreme)) continue;
    linear_coef(p, s, &linear);
    if (linear) return {S.e, x.second, p - symbol(s, x.second)};
  }
  return {};
}
E make_ge0(const Poly& p0) {
  const Exact exact;
  Poly p = p0;
  if (prove(p)) return make_true();
  if (prove(-p - constant(1))) return make_false();
  int64_t g = 0;
  int variables = 0;
  for (const auto& x : p.terms)
    if (x.first) g = std::gcd(g, x.second), variables++;
  if (g > 1)  // g q + r >= 0 with 0 <= r < g is q >= 0
    for (auto& x : p.terms) x.second = x.second / g - (x.second % g < 0);
  std::erase_if(p.terms, [](const auto& x) { return x.second == 0; });

  if (const auto& last = p.terms.back(); variables == 1 && degree(last.first) == 1) {
    const Symbol& S = symbol_info(factor(last.first, 0));
    if (S.k == SymbolKind::Quotient && (last.second == 1 || last.second == -1)) {  // floor(P / d) >= n  is  P >= n d
      const Poly c = constant(p.constant_term()) * S.d, P = S.P;
      const Poly q = last.second == 1 ? P + c : c + constant(S.d - 1) - P;
      exact.check();
      return make_ge0(q);
    }
  }
  if (const SplitTerm t = splittable_term(p, true); t.e) {
    const bool select = t.e->k == Kind::Select;
    const Poly a = t.rest + poly_of(t.e->a[select ? 1 : 0]) * t.c, b = t.rest + poly_of(t.e->a[select ? 2 : 1]) * t.c;
    exact.check();
    if (select) return make_or(make_and(t.e->a[0], make_ge0(a)), make_and(make_not(t.e->a[0]), make_ge0(b)));
    return (t.e->op == Op::IMin) == (t.c == 1) ? make_and(make_ge0(a), make_ge0(b)) : make_or(make_ge0(a), make_ge0(b));
  }
  exact.check();
  Expr e = node(Kind::AtLeastZero, Ty::I1);
  e.p = std::move(p);
  return intern(std::move(e));
}
// (a | b) / 2^n == 0 for a, b >= 0: both are below 2^n. Compilers write range checks of several indices like this.
static E below_power_of_two(const Poly& p) {
  if (p.terms.size() != 1 || degree(p.terms[0].first) != 1) return nullptr;
  const Symbol S = symbol_info(factor(p.terms[0].first, 0));
  if (S.k != SymbolKind::Quotient || (S.d & (S.d - 1)) != 0) return nullptr;
  const E e = sole_atom(S.P);
  if (!e || e->k != Kind::Op || e->op != Op::IOr) return nullptr;
  const Poly a = poly_of(e->a[0]), b = poly_of(e->a[1]);
  if (!prove(a) || !prove(b)) return nullptr;
  return make_and(make_ge0(constant(S.d - 1) - a), make_ge0(constant(S.d - 1) - b));
}
E make_eq0(const Poly& p) {
  if (p.is_zero()) return make_true();
  if (p.is_constant()) return make_false();
  if (const E e = below_power_of_two(p)) return e;
  const Bounds r = range(p);
  if (r.lo > 0 || r.hi < 0) return make_false();
  if (r.lo >= 0 || prove(p)) return make_ge0(-p);
  if (r.hi <= 0 || prove(-p)) return make_ge0(p);
  const Exact exact;
  if (const SplitTerm t = splittable_term(p, false); t.e) {
    const Poly a = t.rest + poly_of(t.e->a[1]) * t.c, b = t.rest + poly_of(t.e->a[2]) * t.c;
    exact.check();
    return make_or(make_and(t.e->a[0], make_eq0(a)), make_and(make_not(t.e->a[0]), make_eq0(b)));
  }
  Expr e = node(Kind::IsZero, Ty::I1);
  e.p = p.terms.back().second < 0 ? -p : p;
  exact.check();
  return intern(std::move(e));
}
// A constant that means the same with and without flushing of subnormals to zero.
static bool foldable(E x) { return x->k == Kind::FloatConst && (x->c == 0 || (x->ty == Ty::F32 ? std::isnormal(float(x->c)) : std::isnormal(x->c))); }
E make_fcmp(int predicate, E a, E b) {
  if (is_unknown(a) || is_unknown(b)) return is_unknown(a) ? a : b;
  if (foldable(a) && foldable(b)) return (predicate & (a->c == b->c ? 1 : a->c > b->c ? 2 : 4)) != 0 ? make_true() : make_false();
  Expr e = node(Kind::FCmp, Ty::I1);
  e.aux = predicate;
  e.a = {a, b};
  return intern(std::move(e));
}

// ---- operations -----------------------------------------------------------------------------------------------------------------------------------

// Folding a constant is right for every rounding of subnormals only if there are none. Doubles hold the exact result of + - * / on floats well enough: rounding
// it to float gives what a float operation gives (53 >= 2 * 24 + 2 bits).
static E folded(double v, Ty ty) {
  const double r = ty == Ty::F32 ? double(float(v)) : v;
  const bool plain = ty == Ty::F32 ? std::isnormal(float(v)) : std::isnormal(v);
  return plain || (r == 0 && v == 0) ? make_float(r, ty) : nullptr;
}
// An accumulator that takes one more step.
static E extended_fold(E fold, StepOp op, E x, E y = nullptr) {
  std::vector<Step> steps = fold->steps;
  Step s;
  s.op = op, s.x = x, s.y = y;
  steps.push_back(std::move(s));
  return make_fold(fold->a[0], std::move(steps));
}
// Minimum or maximum of signed integers.
static E extreme(Op op, Ty ty, E a, E b) {
  const Poly d = poly_of(a) - poly_of(b);
  const bool minimum = op == Op::IMin;
  if (prove(d)) return minimum ? b : a;
  if (prove(-d)) return minimum ? a : b;
  for (const auto& [bound, other] : {std::pair(a, b), std::pair(b, a)}) {  // max(c, p) = max(0, p - c) + c: makes the many ways to write a clamp equal
    if (bound->k != Kind::Int || !bound->p.is_constant() || bound->p.is_zero()) continue;
    const Poly value = poly_of(other);
    if (value.is_constant()) continue;
    const Bounds r = range(value - bound->p);
    const Int128 half = Int128(1) << (bits_of(ty) - 1);
    if (r.known() && r.lo >= -half && r.hi < half)
      return make_int(poly_of(make_op(op, ty, {make_int(Poly(), ty), make_int(value - bound->p, ty)})) + bound->p, ty);
  }
  return a->id > b->id ? make_raw_op(op, ty, {b, a}) : make_raw_op(op, ty, {a, b});
}
// The float with the bits of an integer.
static E float_of_bits(Ty ty, E x) {
  if (x->k == Kind::Int && x->p.is_constant()) {
    const uint64_t bits = uint64_t(x->p.constant_term());
    return make_float(ty == Ty::F32 ? double(std::bit_cast<float>(uint32_t(bits))) : std::bit_cast<double>(bits), ty);
  }
  if (x->k == Kind::Int)
    if (const E s = sole_atom(x->p)) x = s;
  if (x->k == Kind::Op && x->op == Op::FloatBits && x->a[0]->ty == ty) return x->a[0];
  if (x->k == Kind::Load && bits_of(x->ty) == bits_of(ty)) return make_load(x->p, ty);
  return make_raw_op(Op::BitsFloat, ty, {x});
}
static bool has_quotient(const Poly& p) {
  for (const auto& x : p.terms)
    for (int i = 0; i < 4 && factor(x.first, i); i++)
      if (symbol_info(factor(x.first, i)).k == SymbolKind::Quotient) return true;
  return false;
}
// x ^ c as a polynomial, where that needs no division: x + c - 2 (x & c), and x & c is a polynomial if the digits of x at the ones of c are known. Null otherwise. The
// operation itself is the better form in general, because its range is known.
static E exclusive_or(Ty ty, const Poly& x, const Poly& y) {
  if (x.is_constant() && !y.is_constant()) return exclusive_or(ty, y, x);
  if (!y.is_constant()) return nullptr;
  const int64_t c = y.constant_term(), lowest = c & -c;
  if (x.is_constant()) return make_int(constant(x.constant_term() ^ c), ty);
  if (c <= 0 || c >= int64_t(1) << 60 || ((c + lowest) & c) != 0) return nullptr;  // not one run of ones
  const Exact exact;
  const Poly field = floor_div(x, lowest) * lowest - floor_div(x, c + lowest) * (c + lowest);
  if (exact.wrapped() || has_quotient(field)) return nullptr;
  const Poly r = x + y - field * 2;
  return exact.wrapped() ? nullptr : make_int(r, ty);
}
E make_op(Op op, Ty ty, std::vector<E> a) {
  for (E x : a)
    if (is_unknown(x)) return x;
  const bool constants = std::all_of(a.begin(), a.end(), foldable);
  const auto sort_factors = [&a] { if (a[0]->id > a[1]->id) std::swap(a[0], a[1]); };  // IEEE + * min max commute
  switch (op) {
    case Op::FAdd:
      if (const E r = constants ? folded(a[0]->c + a[1]->c, ty) : nullptr) return r;
      if ((a[0]->k == Kind::Fold) != (a[1]->k == Kind::Fold)) {
        const int fold = a[0]->k == Kind::Fold ? 0 : 1;
        return extended_fold(a[size_t(fold)], StepOp::Add, a[size_t(1 - fold)]);
      }
      sort_factors();
      break;
    case Op::FSub:
      if (const E r = constants ? folded(a[0]->c - a[1]->c, ty) : nullptr) return r;
      if (a[0]->k == Kind::Fold) return extended_fold(a[0], StepOp::Sub, a[1]);
      break;
    case Op::FMul:
      if (const E r = constants ? folded(a[0]->c * a[1]->c, ty) : nullptr) return r;
      sort_factors();
      break;
    case Op::FDiv:
      if (const E r = constants && a[1]->c != 0 ? folded(a[0]->c / a[1]->c, ty) : nullptr) return r;
      break;
    case Op::FNeg:
      if (constants) return make_float(-a[0]->c, ty);
      if (a[0]->k == Kind::Op && a[0]->op == Op::FNeg) return a[0]->a[0];
      break;
    case Op::Fma:
      sort_factors();
      if (a[2]->k == Kind::Fold) return extended_fold(a[2], StepOp::Fma, a[0], a[1]);
      break;
    case Op::FCast:
      if (a[0]->ty == ty) return a[0];
      if (const E r = constants ? folded(a[0]->c, ty) : nullptr) return r;
      break;
    case Op::FloatBits:
      if (a[0]->k == Kind::Op && a[0]->op == Op::BitsFloat && a[0]->a[0]->ty == ty) return a[0]->a[0];
      if (a[0]->k == Kind::Load) return make_int(poly_of(make_load(a[0]->p, ty)), ty);
      break;
    case Op::BitsFloat: return float_of_bits(ty, a[0]);
    case Op::IMin: case Op::IMax: return extreme(op, ty, a[0], a[1]);
    case Op::UMin: case Op::UMax: {        // the same as signed numbers if both are below half of the range
      const Bounds x = range(poly_of(a[0])), y = range(poly_of(a[1]));
      const Int128 half = Int128(1) << (bits_of(ty) - 1);
      if (x.lo >= 0 && y.lo >= 0 && x.hi < half && y.hi < half) return extreme(op == Op::UMin ? Op::IMin : Op::IMax, ty, a[0], a[1]);
      break;
    }
    case Op::IXor:
      if (const E r = exclusive_or(ty, poly_of(a[0]), poly_of(a[1]))) return r;
      break;
    case Op::FMin: case Op::FMax:
      if (constants && a[0]->c != a[1]->c) return (a[0]->c < a[1]->c) == (op == Op::FMin) ? a[0] : a[1];
      sort_factors();
      break;
    default: break;
  }
  return make_raw_op(op, ty, std::move(a));
}

// ---- selects --------------------------------------------------------------------------------------------------------------------------------------

// Compilers add special cases to loops: "if the loop runs at least once", "if rounds are left after the unrolled loop". The value after such a loop is a select
// whose branches agree wherever the condition allows them to meet; this section finds the one general form.

E recurrence_of(E e) {
  if (e->k == Kind::Int)
    if (const E q = sole_atom(e->p); q && bits_of(q->ty) == bits_of(e->ty)) e = q;
  return e->k == Kind::Recurrence ? e : nullptr;
}
static E fold_of(E e) {
  if (e->k == Kind::Int)
    if (const E q = sole_atom(e->p)) e = q;
  return e->k == Kind::Fold ? e : nullptr;
}
// c holds exactly if D >= 1, and D >= 0 always. So where c does not hold, D is 0.
static bool guards_nonzero(E c, const Poly& D) { return prove(D) && make_ge0(D - constant(1)) == c; }

// Do these conditions together imply q >= 0? Splits disjunctions into cases.
static bool entails(std::vector<E> conditions, const Poly& q, int depth = 0) {
  std::vector<E> known;
  while (!conditions.empty()) {
    const E c = conditions.back();
    conditions.pop_back();
    if (c->k == Kind::False || std::find(known.begin(), known.end(), make_not(c)) != known.end()) return true;  // cannot happen
    if (c->k == Kind::And) conditions.insert(conditions.end(), c->a.begin(), c->a.end());
    else if (c->k != Kind::Or) known.push_back(c);
    else {
      return depth <= 6 && std::all_of(c->a.begin(), c->a.end(), [&](E x) {
        std::vector<E> one = conditions;
        one.insert(one.end(), known.begin(), known.end());
        one.push_back(x);
        return entails(std::move(one), q, depth + 1);
      });
    }
  }
  const Assume assume(known);
  return prove(q);
}
static bool entails_zero(const std::vector<E>& conditions, const Poly& q) { return entails(conditions, q) && entails(conditions, -q); }

static E as_value(E e) { return is_float(e->ty) || e->k == Kind::Int ? e : make_int(poly_of(e), e->ty); }
bool is_unrolled(const RecurrenceView& M, const std::vector<int>& at, const std::vector<E>& step, const std::vector<E>& ph, int t, int u, const Poly& shift) {
  const size_t states = step.size();
  std::vector<E> now;
  for (size_t i = 0; i < states; i++) now.push_back(as_value(M.ph(at[i])));
  for (int round = 0; round < u; round++) {
    Substitution s;
    s.symbols[t] = symbol(M.t(), u) + constant(round) + shift;
    for (size_t i = 0; i < states; i++) s.values[ph[i]] = now[i];
    std::vector<E> next;
    for (E x : step) next.push_back(substitute(x, s));
    now = std::move(next);
  }
  for (size_t i = 0; i < states; i++)
    if (now[i] != M.step(at[i])) return false;
  return true;
}

// One value of a nest of selects, and the conditions under which it is chosen.
struct Case {
  std::vector<E> conditions;
  E value;
};
static bool collect_cases(E e, std::vector<E> conditions, std::vector<Case>& out) {
  E q = e;
  if (e->k == Kind::Int)
    if (const E p = sole_atom(e->p); p && p->k == Kind::Select && p->ty == e->ty) q = p;
  if (q->k != Kind::Select) {
    out.push_back({std::move(conditions), e});
    return out.size() <= 6;
  }
  conditions.push_back(q->a[0]);
  if (!collect_cases(q->a[1], conditions, out)) return false;
  conditions.back() = make_not(q->a[0]);
  return collect_cases(q->a[2], std::move(conditions), out);
}
// Does the recurrence `general` have the value of case `c` wherever that case is chosen?
static bool agrees(const Case& c, E general) {
  const E x = recurrence_of(general), y = recurrence_of(c.value);
  const RecurrenceView X(x);
  if (c.value == general) return true;
  if (c.value == X.init(x->aux) && entails_zero(c.conditions, X.T())) return true;  // no rounds at all
  if (!y || RecurrenceView(y).states != X.states || X.states > 4) return false;
  const RecurrenceView Y(y);
  std::vector<E> step, ph;
  for (int i = 0; i < X.states; i++) step.push_back(X.step(i)), ph.push_back(X.ph(i));
  for (int u = 1; u <= 8; u++) {
    if (!entails_zero(c.conditions, X.T() - Y.T() * u)) continue;
    std::vector<int> at(size_t(X.states));  // state i of X is state at[i] of Y
    std::iota(at.begin(), at.end(), 0);
    do {
      bool same_start = at[size_t(x->aux)] == y->aux;
      for (int i = 0; i < X.states; i++) same_start = same_start && X.init(i) == Y.init(at[size_t(i)]);
      if (same_start && is_unrolled(Y, at, step, ph, X.t(), u, Poly())) return true;
    } while (std::next_permutation(at.begin(), at.end()));
  }
  return false;
}
static E join_recurrences(E c, E a, E b) {
  std::vector<Case> cases;
  if (!collect_cases(a, {c}, cases) || !collect_cases(b, {make_not(c)}, cases)) return nullptr;
  for (const Case& g : cases)
    if (recurrence_of(g.value) && std::all_of(cases.begin(), cases.end(), [&](const Case& l) { return agrees(l, g.value); })) return g.value;
  return nullptr;
}
// Is `general` right for `special` too, given that `special` is chosen only where c does not hold? It is if its last loop does nothing there, or no more than
// the last loop of `special`.
static bool fold_covers(E c, E general, E special) {
  const E x = fold_of(general), y = fold_of(special);
  if (!x || x->ty != general->ty || x->steps.empty() || !x->steps.back().loop) return false;
  const E start = y ? y->a[0] : special;
  const size_t steps = y ? y->steps.size() : 0;
  const Step& last = x->steps.back();
  if (start != x->a[0] || !(steps + 1 == x->steps.size() || steps == x->steps.size())) return false;
  for (size_t i = 0; i + 1 < x->steps.size(); i++)
    if (!identical(x->steps[i], y->steps[i])) return false;
  if (steps + 1 == x->steps.size()) return guards_nonzero(c, last.T);
  const Step& other = y->steps.back();
  if (!other.loop || other.body.size() != last.body.size()) return false;
  const std::vector<Step> body = replace(other.body, other.counter, symbol(last.counter));
  return std::equal(body.begin(), body.end(), last.body.begin(), [](const Step& p, const Step& q) { return identical(p, q); }) &&
         guards_nonzero(c, last.T - other.T);
}
E make_select(E c, E a, E b) {
  if (a == b) return a;
  if (c->k == Kind::True) return a;
  if (c->k == Kind::False) return b;
  if (is_unknown(c)) return make_unknown(a->ty, "select on an unknown condition");
  if (is_unknown(a) || is_unknown(b)) return is_unknown(a) ? a : b;
  if (a->ty == Ty::I1) return make_or(make_and(c, a), make_and(make_not(c), b));

  for (const auto& [condition, general, special] : {std::tuple(c, a, b), std::tuple(make_not(c), b, a)}) {
    if (const E x = recurrence_of(general))
      if (const RecurrenceView r(x); r.init(x->aux) == special && guards_nonzero(condition, r.T())) return general;
    if (fold_covers(condition, general, special)) return general;
  }
  if (recurrence_of(a) || recurrence_of(b)) {
    try {
      if (const E j = join_recurrences(c, a, b)) return j;
    } catch (const Refusal&) {}  // grew too large; the select itself is still right
  }
  const auto is_signed_number = [](E e) {
    const Bounds r = range(poly_of(e));
    const Int128 half = Int128(1) << (bits_of(e->ty) - 1);
    return r.lo >= -half && r.hi < half;
  };
  if (!is_float(a->ty) && c->k == Kind::AtLeastZero && is_signed_number(a) && is_signed_number(b)) {  // a - b >= 0 ? a : b
    const Poly d = poly_of(a) - poly_of(b);
    const bool maximum = c->p == d || c->p == d - constant(1);
    if (maximum || c->p == -d || c->p == -d - constant(1)) return make_int(poly_of(make_op(maximum ? Op::IMax : Op::IMin, a->ty, {a, b})), a->ty);
  }
  Expr e = node(Kind::Select, a->ty);
  e.a = {c, a, b};
  const E r = intern(std::move(e));
  return is_float(a->ty) ? r : make_int(poly_of(r), a->ty);
}

}  // namespace gw::lift
