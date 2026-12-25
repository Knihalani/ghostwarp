// exp_log_f64.h - fp64 exponentials, logarithms, pow.
#pragma once
#include "mathlib/device/ops.h"
#include "mathlib/device/tables_f64.h"

namespace gwm {

GWM_INLINE double exp(double x) {
  constexpr double kLn2HighD = 0x1.62e42fefa39efp-1, kLn2LowD = 0x1.abc9e3b39803fp-56;
  x = min_or_second(720.0, x);  // beyond: inf and 0
  x = max_or_second(-750.0, x);
  const double n = round_even(x * 0x1.71547652b82fep+0);
  double r = fma(n, -kLn2HighD, x);
  r = fma(n, -kLn2LowD, r);
  double p = horner(r, kExpD);
  p = fma(p, r, 1.0);
  p = fma(p, r, 1.0);
  return scale_by_power(p, n);
}

GWM_INLINE double exp2_centred(double r) { return fma(horner(r, kExp2D), r, 1.0); }  // |r| <= 1/2
GWM_INLINE double exp2(double x) {
  const double r = centred_fraction(x);
  return scale_by_power(exp2_centred(r), x - r);
}

// Logarithms: x = m * 2^e with m in [0.75, 1.5). The segment i of m, from its top four fraction bits, has a short reciprocal c with r = m c - 1 exact:
//     log x = (e log 2 - log c) + r + r^2 q(r).
// The bracket is exact for its high part, and the sum with r is compensated.
struct LogSplit { double e, r; int64_t i; };
GWM_INLINE LogSplit split_for_log(double x) {
  const double m = mantissa75(x);
  const int64_t i = to_bits(m) >> 48;
  return {exponent75(x), fma(m, table(kLogReciprocalD, i), -1.0), i};
}
// high + leading + (low + tail), where high + leading is computed without loss. The result for infinite `high` is `high`.
GWM_INLINE double add_log_parts(double e, double high, double leading, double low, double tail) {
  const double sum = high + leading, lost = (high - sum) + leading;
  return select(abs(e) < kInf<double>, sum + (tail + (low + lost)), sum);
}
GWM_INLINE double log(double x) {
  constexpr double kHigh = 0x1.62e42fefap-1, kLow = 0x1.cf79abc9e3b3ap-40;  // ln 2; e * kHigh is exact
  const LogSplit s = split_for_log(x);
  const double high = fma(s.e, kHigh, table(kLnHighD, s.i)), low = fma(s.e, kLow, table(kLnLowD, s.i));
  return add_log_parts(s.e, high, s.r, low, horner(s.r, kLog1pTailD) * (s.r * s.r));
}
GWM_INLINE double log2(double x) {
  constexpr double kHigh = 0x1.71547652b82fep+0, kLow = 0x1.777d0ffda0d24p-56;  // log2(e)
  const LogSplit s = split_for_log(x);
  const double leading = s.r * kHigh;
  const double low = table(kLog2LowD, s.i) + fma(s.r, kLow, fma(s.r, kHigh, -leading));
  return add_log_parts(s.e, s.e + table(kLog2HighD, s.i), leading, low, horner(s.r, kLog1pTailD) * (s.r * s.r) * kHigh);
}
GWM_INLINE double log10(double x) {
  constexpr double kHigh = 0x1.34413509fp-2, kLow = 0x1.e7fbcc47c4acdp-40;                // log10(2); e * kHigh is exact
  constexpr double kScale = 0x1.bcb7b1526e50ep-2, kScaleLow = 0x1.95355baaafad3p-57;       // log10(e)
  const LogSplit s = split_for_log(x);
  const double high = fma(s.e, kHigh, table(kLog10HighD, s.i));
  const double leading = s.r * kScale;
  const double low = fma(s.e, kLow, table(kLog10LowD, s.i)) + fma(s.r, kScaleLow, fma(s.r, kScale, -leading));
  return add_log_parts(s.e, high, leading, low, horner(s.r, kLog1pTailD) * (s.r * s.r) * kScale);
}

// ---- pow -----------------------------------------------------------------------------------------------------------------------------------------------------------

// log2 of x > 0 as an unevaluated sum.
struct Double2 { double high, low; };
GWM_INLINE Double2 log2_double_length(double x) {
  constexpr double kC1 = 0x1.71547652b82fep+0, kC1Low = 0x1.777d0ffda0d24p-56;   // log2(e)
  constexpr double kC2 = -0x1.71547652b82fep-1, kC2Low = -0x1.777d0ffda0d24p-57;  // -log2(e) / 2
  const LogSplit s = split_for_log(x);
  const double r = s.r, whole = s.e + table(kLog2HighD, s.i);
  const double p1 = r * kC1, p1_low = fma(r, kC1Low, fma(r, kC1, -p1));
  const double r2 = r * r, r2_low = fma(r, r, -r2);
  const double p2 = r2 * kC2, p2_low = fma(r2_low, kC2, fma(r2, kC2Low, fma(r2, kC2, -p2)));
  const double tail = horner(r, kPowTailD) * (r2 * r);
  const double u = p2 + tail, u_low = (p2 - u) + tail;
  const double v = p1 + u, v_low = (p1 - v) + u;
  const double high = whole + v;
  return {high, ((whole - high) + v) + (v_low + (u_low + (p1_low + (p2_low + table(kLog2LowD, s.i)))))};
}
GWM_INLINE double pow_positive(double x, double y) {
  const Double2 l = log2_double_length(x);
  const double product = y * l.high, product_low = fma(y, l.low, fma(y, l.high, -product));
  const double f = centred_fraction(product), n = product - f;
  const double fraction = select(abs(product) < 2048.0, f + product_low, 0.0);
  return scale_by_power(exp2_centred(fraction), n);
}
GWM_INLINE double pow_any_f64(double x, double y) {
  const double a = abs(x), inf = kInf<double>;
  double z = pow_positive(a, y);
  const double half = y * 0.5;
  const bool integer = round_even(y) == y, even = round_even(half) == half;
  z = select(sign_bit(x), select(integer, select(even, z, -z), select(a + a == a, z, kNan<double>)), z);
  const bool grows = (a > 1.0) == (y > 0.0);
  z = select(abs(y) == inf, select(a == 1.0, 1.0, select(grows, inf, 0.0)), z);
  z = select(is_nan(x) | is_nan(y), x + y, z);
  return select((y == 0.0) | (x == 1.0), 1.0, z);
}
GWM_SLOW_PATH2(double, pow_any_f64, double, double)
GWM_INLINE double pow(double x, double y) { return or_pow_any_f64(is_unusual(x) | is_unusual(y) | sign_bit(x), pow_positive(x, y), x, y); }

}  // namespace gwm
