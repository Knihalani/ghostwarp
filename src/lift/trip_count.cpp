// The number of rounds of a loop, from its exit test.
#include <llvm/IR/InstrTypes.h>

#include "lift/evaluate_internal.h"

namespace gw::lift {

using llvm::CmpInst;

// The first t >= 0 with D(t) >= 0, for D linear in t.
static Poly first_nonnegative(const Poly& D, int t) {
  const int64_t slope = linear_coef(D, t);
  const Poly start = D - symbol(t, slope);
  if (uses(start, t)) throw Refusal("the exit test of a loop is not linear in the number of rounds");
  if (prove(start)) return Poly();  // at once, whatever the slope
  if (slope <= 0) throw Refusal(slope ? "a loop counts away from its bound" : "a loop never ends, or its bound has an unknown sign");
  const Poly q = floor_div(constant(slope - 1) - start, slope);  // ceil(-start / slope)
  if (prove(q)) return q;
  if (prove(-q)) return Poly();
  throw Refusal("a loop may or may not run");
}
// The first t >= 0 with D(t) == 0 modulo 2^bits.
static Poly first_zero(const Poly& D, int t, int bits) {
  int64_t slope = linear_coef(D, t);
  Poly start = D - symbol(t, slope);
  if (uses(start, t)) throw Refusal("the exit test of a loop is not linear in the number of rounds");
  if (slope == 0) throw Refusal("a loop never ends");
  if (slope < 0) slope = -slope, start = -start;
  Poly q;  // -start / slope
  for (const auto& x : start.terms) {
    if (x.second % slope) throw Refusal("a loop may step over its bound");
    q.terms.push_back({x.first, -x.second / slope});
  }
  const Int128 period = Int128(1) << bits;
  if (!prove(q)) {  // counts through the wrap: 2^bits / slope rounds are one turn
    const Poly wrapped = q + constant(bits < 64 && period % slope == 0 ? int64_t(period / slope) : 0);
    if (q.is_constant() && prove(wrapped)) return wrapped;
    throw Refusal("a loop may run past its bound");
  }
  const Bounds b = range(start);
  if (!(b.lo > -period && b.hi < period)) throw Refusal("the bound of a loop may wrap");
  return q;
}

Poly first_failure(int predicate, E ex, E ey, int t) {
  if (is_unknown(ex) || is_unknown(ey) || ex->ty == Ty::I1) throw Refusal("the exit test of a loop is not understood");
  const Exact exact;
  const int bits = bits_of(ex->ty);
  Poly x = poly_of(ex), y = poly_of(ey);
  const auto undetermined = [t](const Poly& p) {
    return uses(p, [t](int s) { return s != t && symbol_info(s).k == SymbolKind::Counter && symbol_info(s).hi >= kInfinite; },
                [](E e) { return e->k == Kind::Placeholder || e->k == Kind::Unknown; });
  };
  if (undetermined(x) || undetermined(y)) throw Refusal("the exit of a loop depends on data it computes");
  const auto checked = [&exact](Poly q) { exact.check(); return q; };
  if (predicate == CmpInst::ICMP_NE) return checked(first_zero(x - y, t, bits));
  if (predicate == CmpInst::ICMP_EQ) {
    if (prove(x - y - constant(1)) || prove(y - x - constant(1))) return Poly();
    throw Refusal("a loop continues on equality");
  }
  // Both sides are compared as signed or unsigned numbers. Their representatives must be the true values for t = 0 and for the final t; in between they are
  // because x and y are linear in t.
  const bool is_signed = CmpInst::isSigned(CmpInst::Predicate(predicate));
  const auto true_value = [&](const Poly& p, Poly& out) { return is_signed ? as_signed(p, bits, out) : as_unsigned(p, bits, out); };
  for (Poly* p : {&x, &y}) {
    Poly start;
    if (!true_value(replace(*p, t, Poly()), start)) throw Refusal("the bound of a loop may wrap");
    *p = *p + (start - replace(*p, t, Poly()));
  }
  Poly D;  // the loop continues while D < 0
  switch (predicate) {
    case CmpInst::ICMP_SLT: case CmpInst::ICMP_ULT: D = x - y; break;
    case CmpInst::ICMP_SLE: case CmpInst::ICMP_ULE: D = x - y - constant(1); break;
    case CmpInst::ICMP_SGT: case CmpInst::ICMP_UGT: D = y - x; break;
    default: D = y - x - constant(1); break;
  }
  const Poly q = first_nonnegative(D, t);
  for (const Poly* p : {&x, &y}) {
    Poly end;
    const Poly at_end = replace(*p, t, q);
    if (!true_value(at_end, end) || !(end == at_end)) throw Refusal("the counter of a loop may wrap");
  }
  return checked(q);
}

}  // namespace gw::lift
