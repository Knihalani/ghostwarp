// tail_f64.h - fp64: exp10, expm1, log1p, tan, functions of multiples of pi, inverse trigonometric, hyperbolic and inverse hyperbolic functions, cube roots, norms,
// error functions, integer powers.
//
// Where one rounding too many would break the bound, a value is carried as an unevaluated sum of two numbers (Double2).
#pragma once
#include "mathlib/device/exp_log_f64.h"
#include "mathlib/device/ops.h"
#include "mathlib/device/roots_f64.h"
#include "mathlib/device/tables_tail_f64.h"
#include "mathlib/device/tail_f32.h"
#include "mathlib/device/trig_f64.h"

namespace gwm {

// ---- sums of two numbers ----------------------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE Double2 add_ordered(double large, double small) {  // exact if |large| >= |small| or large == 0
  const double sum = large + small;
  return {sum, (large - sum) + small};
}
GWM_INLINE Double2 product(double a, double b) {              // exact
  const double p = a * b;
  return {p, fma(a, b, -p)};
}
GWM_INLINE double divide(Double2 a, Double2 b) {              // one rounding, nearly
  a = add_ordered(a.high, a.low), b = add_ordered(b.high, b.low);
  const double inverse = 1.0 / b.high, q = a.high * inverse;
  const double rest = fma(-q, b.high, a.high) + (a.low - q * b.low);
  return fma(rest, inverse, q);
}

// ---- exponentials ------------------------------------------------------------------------------------------------------------------------------------------------------

// e^r - 1, |r| <= 0.35.
GWM_INLINE Double2 expm1_reduced(Double2 r) {
  r = add_ordered(r.high, r.low);
  const Double2 square = product(r.high * 0.5, r.high), lead = add_ordered(r.high, square.high);  // r + r^2/2
  return {lead.high, lead.low + fma(horner(r.high, kExpTailD), square.high * (2.0 * r.high), square.low + r.low)};
}

GWM_INLINE double exp10(double x) {
  x = min_or_second(310.0, x);
  x = max_or_second(-330.0, x);
  const double n = round_even(x * 0x1.a934f0979a371p+1);
  const double t = fma(n, -0x1.34413509f79ffp-2, x);                            // x - n log10(2), exact
  const double t_low = n * 0x1.9dc1da994fd21p-59;
  const Double2 r = product(t, 0x1.26bb1bbb55516p+1);                           // ln 10
  const Double2 e = expm1_reduced({r.high, fma(t, -0x1.f48ad494ea3e9p-53, fma(t_low, 0x1.26bb1bbb55516p+1, r.low))});
  return scale_by_power(1.0 + (e.high + e.low), n);
}

struct Reduced { double n; Double2 r; };
GWM_INLINE Reduced reduce_by_ln2(double x) {                                     // x = n ln 2 + r, |r| <= ln(2) / 2
  const double n = round_even(x * 0x1.71547652b82fep+0);
  const double high = fma(n, -0x1.62e42fefa39efp-1, x);                          // exact
  const Double2 r = add_ordered(high, n * -0x1.abc9e3b39803fp-56);
  return {n, r};
}
GWM_INLINE double power_of_two_exact(double n) { return from_bits(int64_t(uint64_t(to_bits(n + 0x1.8p52) + 1023) << 52)); }  // -1023 < n < 1024

GWM_INLINE double expm1(double x) {
  const double cut = max_or_second(-60.0, min_or_second(710.0, x));
  const Reduced a = reduce_by_ln2(cut);
  const Double2 e = expm1_reduced(a.r);
  const double half_scale = power_of_two_exact(a.n - 1.0);                       // all by half, for n = 1024
  const Double2 sum = add_ordered(half_scale - 0.5, half_scale * e.high);
  const double y = 2.0 * (sum.high + fma(half_scale, e.low, sum.low));
  return select(abs(x) < 0x1p-54, x, y);
}

// ---- log1p ----------------------------------------------------------------------------------------------------------------------------------------------------------------

// log(1 + x) + extra * ln 2
GWM_INLINE double log1p_plus(double x, double extra) {
  constexpr double kHigh = 0x1.62e42fefap-1, kLow = 0x1.cf79abc9e3b3ap-40;
  const double u = 1.0 + x;
  const double lost = select(abs(x) < 1.0, x - (u - 1.0), 1.0 - (u - x));        // 1 + x - u, exact
  const LogSplit s = split_for_log(u);
  const double e = s.e + extra;
  const double correction = select(abs(s.e) < 100.0, lost * table(kLogReciprocalD, s.i) * power_of_two_exact(-s.e), 0.0);
  const Double2 r = add_ordered(s.r, correction);
  const double high = fma(e, kHigh, table(kLnHighD, s.i)), low = fma(e, kLow, table(kLnLowD, s.i));
  return add_log_parts(e, high, r.high, low + r.low, horner(r.high, kLog1pTailD) * (r.high * r.high));
}
GWM_INLINE double log1p(double x) { return select(abs(x) < 0x1p-54, x, log1p_plus(x, 0.0)); }

// ---- trigonometric functions ------------------------------------------------------------------------------------------------------------------------------------------------

// Sine and cosine of r, |r| <= pi/4.
GWM_INLINE Double2 sin_quarter(Double2 r) {
  const double s = r.high * r.high;
  return {r.high, fma(horner(s, kSinQuarterD), s * r.high, r.low * fma(s, -0.5, 1.0))};
}
GWM_INLINE Double2 cos_quarter(Double2 r) {
  const double s = r.high * r.high, half = s * 0.5;
  const Double2 lead = add_ordered(1.0, -half);
  return {lead.high, lead.low + fma(horner(s, kCosQuarterD), s * s, -r.high * r.low) - 0.5 * fma(r.high, r.high, -s)};
}
GWM_INLINE double value(Double2 a) { return a.high + a.low; }

GWM_HOST_PATH1(double, tan_huge, double)
GWM_INLINE double tan(double x) {
  const double t = fma(x, 0x1.45f306dc9c883p-1, kToIntegerD), q = t - kToIntegerD;
  const double a = fma(q, -0x1.921fb54442d18p+0, x), b = q * -0x1.1a62633145c06p-54;
  const double sum = a + b, back = sum - a;                                      // a may be smaller than b
  const Double2 r = {sum, ((a - (sum - back)) + (b - back)) + fma(q, -0x1.1a62633145c06p-54, -b) + q * -0x1.c1cd129024e08p-107};
  const Double2 s = sin_quarter(r), c = cos_quarter(r);
  const bool odd = (to_bits(t) & 1) != 0;
  const double y = divide({select(odd, -c.high, s.high), select(odd, -c.low, s.low)}, {select(odd, s.high, c.high), select(odd, s.low, c.low)});
  return or_tan_huge(!(abs(x) <= kFastPiD), select(x == 0.0, x, y), x);
}

struct QuarterPi { Double2 sine, cosine; int64_t n; };
GWM_INLINE QuarterPi sincos_pi(double x) {
  const double reduced = select(is_finite(x), x - 2.0 * round_even(0.5 * x), kNan<double>);  // in [-1, 1], exact
  const double t = fma(reduced, 2.0, kToIntegerD);
  const double rest = fma(t - kToIntegerD, -0.5, reduced);
  Double2 r = product(rest, 0x1.921fb54442d18p+1);
  r.low = fma(rest, 0x1.1a62633145c07p-53, r.low);
  return {sin_quarter(r), cos_quarter(r), to_bits(t)};
}
GWM_INLINE double sinpi(double x) {
  const QuarterPi q = sincos_pi(x);
  const double y = flip_sign_if((q.n & 2) != 0, select((q.n & 1) != 0, value(q.cosine), value(q.sine)));
  return select(y == 0.0, copy_sign(y, x), y);
}
GWM_INLINE double cospi(double x) {
  const QuarterPi q = sincos_pi(x);
  const double y = flip_sign_if(((q.n + 1) & 2) != 0, select((q.n & 1) != 0, value(q.sine), value(q.cosine)));
  return select(y == 0.0, 0.0, y);
}
GWM_INLINE void sincospi(double x, double* sine, double* cosine) {
  *sine = sinpi(x);
  *cosine = cospi(x);
}

// Angle of the point (x, y), both >= 0 and not both zero or infinite: atan(c) + atan((y - c x) / (x + c y)) for c in {0, 1/2, 1, 3/2, inf} next to y / x.
GWM_INLINE Double2 angle(double x, double y) {
  const bool s1 = y >= x * 0.4375, s2 = y >= x * 0.6875, s3 = y >= x * 1.1875, s4 = y >= x * 2.4375;
  const double c = select(s3, 1.5, select(s2, 1.0, select(s1, 0.5, 0.0)));
  const double numerator = select(s4, -x, fma(-c, x, y)), denominator = select(s4, y, fma(c, y, x));
  const double t = numerator / denominator, z = t * t;
  const double high = select(s4, 0x1.921fb54442d18p+0, select(s3, 0x1.f730bd281f69bp-1, select(s2, 0x1.921fb54442d18p-1, select(s1, 0x1.dac670561bb4fp-2, 0.0))));
  const double low = select(s4, 0x1.1a62633145c07p-54, select(s3, 0x1.007887af0cbbdp-56, select(s2, 0x1.1a62633145c07p-55, select(s1, 0x1.a2b7f222f65e2p-56, 0.0))));
  const Double2 sum = add_ordered(high, t);
  return {sum.high, sum.low + fma(horner(z, kAtanD), z * t, low)};
}
GWM_INLINE double atan(double x) {
  const double a = abs(x);
  return copy_sign(select(a < 0x1p300, value(angle(1.0, min_or_second(a, 0x1p300))), select(is_nan(x), x, 0x1.921fb54442d18p+0)), x);
}
GWM_INLINE double atan2(double y, double x) {
  constexpr double kPiHigh = 0x1.921fb54442d18p+1, kPiLow = 0x1.1a62633145c07p-53;
  double ax = abs(x), ay = abs(y);
  const double largest = max_or_second(ax, ay), smallest = min_or_second(ax, ay);
  // Only the ratio counts: bring extreme numbers into the middle, infinities to 1 or 0.
  const double scale = select(largest > 0x1p1000, 0x1p-600, select(smallest < 0x1p-900, select(largest < 0x1p-400, 0x1p600, 1.0), 1.0));
  ax = ax * scale, ay = ay * scale;
  const bool infinite = largest == kInf<double>;
  ax = select(infinite, select(ax == kInf<double>, 1.0, 0.0), ax);
  ay = select(infinite, select(ay == kInf<double>, 1.0, 0.0), ay);
  ax = select((ax == 0.0) & (ay == 0.0), 1.0, ax);
  const Double2 a = angle(ax, ay);
  const Double2 b = add_ordered(kPiHigh, -a.high);
  const double r = select(sign_bit(x), b.high + (b.low + (kPiLow - a.low)), value(a));
  return select(is_nan(x) | is_nan(y), x + y, copy_sign(r, y));
}

// asin(t) = t + t P(t^2) for t <= 1/2; above, asin(a) = pi/2 - 2 asin(sqrt((1 - a) / 2)).
struct ArcSine { Double2 value; bool large; };
GWM_INLINE ArcSine arc_sine(double a) {
  const bool large = a > 0.5;
  const double z = select(large, fma(a, -0.5, 0.5), a * a);
  const double root = sqrt(z), t = select(large, root, a);
  const double lost = select(large & (root > 0.0), fma(-root, root, z) / (2.0 * root), 0.0);  // sqrt(z) - root
  return {{t, fma(horner(z, kAsinD), z * t, lost)}, large};
}
GWM_INLINE double asin(double x) {
  constexpr double kHalfPi = 0x1.921fb54442d18p+0, kHalfPiLow = 0x1.1a62633145c07p-54;
  const ArcSine s = arc_sine(abs(x));
  const Double2 d = add_ordered(kHalfPi, -2.0 * s.value.high);
  return copy_sign(select(s.large, d.high + (d.low + fma(s.value.low, -2.0, kHalfPiLow)), value(s.value)), x);
}
GWM_INLINE double acos(double x) {
  constexpr double kHalfPi = 0x1.921fb54442d18p+0, kHalfPiLow = 0x1.1a62633145c07p-54;
  const ArcSine s = arc_sine(abs(x));
  const Double2 middle = add_ordered(kHalfPi, flip_sign_if(!sign_bit(x), s.value.high));
  const double small = middle.high + (middle.low + (kHalfPiLow + flip_sign_if(!sign_bit(x), s.value.low)));
  const Double2 d = add_ordered(2.0 * kHalfPi, -2.0 * s.value.high);
  const double negative = d.high + (d.low + fma(s.value.low, -2.0, 2.0 * kHalfPiLow));
  return select(s.large, select(sign_bit(x), negative, 2.0 * value(s.value)), small);
}

// ---- hyperbolic functions ---------------------------------------------------------------------------------------------------------------------------------------------------

// sinh(a) / 2 and cosh(a) / 2 for a in [0, kSinhOverflow]. With a = n ln 2 + r, p = 2^n, q = 2^-n:
//   2 sinh a = (p - q) cosh r + (p + q) sinh r,   2 cosh a = (p + q) cosh r + (p - q) sinh r.
constexpr double kSinhOverflow = 710.6;  // both are infinite from 710.4759 on; the exponent n = 1026 from 710.83 on would not fit
struct SinhCosh { Double2 sinh, cosh; };
GWM_INLINE SinhCosh half_sinh_cosh(double a) {
  const Reduced x = reduce_by_ln2(a);
  const double r = x.r.high, z = r * r;
  const double sinh_tail = fma(horner(z, kSinhD), z * r, x.r.low), cosh_rest = fma(horner(z, kCoshD), z, r * x.r.low);  // sinh r - r, cosh r - 1
  const double p = power_of_two_exact(x.n - 2.0), q = power_of_two_exact(max_or_second(-2.0 - x.n, -1022.0));  // a larger q does not count
  const double difference = p - q, sum = p + q;
  const double lost = (p - difference) - q;                                      // q is below the last bit of p for n > 26
  const Double2 s1 = product(sum, r), s = add_ordered(difference, s1.high);
  const Double2 c1 = product(difference, r), c = add_ordered(sum, c1.high);
  return {{s.high, s.low + (lost + s1.low + fma(difference, cosh_rest, sum * sinh_tail))}, {c.high, c.low + (((p - sum) + q) + c1.low + fma(sum, cosh_rest, difference * sinh_tail))}};
}
GWM_INLINE double sinh(double x) {
  const double a = abs(x);
  const double y = 2.0 * value(half_sinh_cosh(min_or_second(a, kSinhOverflow)).sinh);
  return copy_sign(select(a < 0x1p-28, a, select(a < kSinhOverflow, y, a * kInf<double>)), x);
}
GWM_INLINE double cosh(double x) {
  const double a = abs(x);
  const double y = 2.0 * value(half_sinh_cosh(min_or_second(a, kSinhOverflow)).cosh);
  return select(a < kSinhOverflow, y, a * kInf<double>);
}
GWM_INLINE double tanh(double x) {
  const double a = abs(x);
  const SinhCosh h = half_sinh_cosh(min_or_second(a, 30.0));
  return copy_sign(select(a < 0x1p-28, a, select(a < 30.0, divide(h.sinh, h.cosh), select(is_nan(x), x, 1.0))), x);
}
GWM_INLINE double asinh(double x) {
  const double a = abs(x);
  const bool huge = a > 0x1p28;                                                  // asinh(a) = log(2 a) up to 1 / (4 a^2)
  const double v = select(huge, a - 1.0, a + a * a / (1.0 + sqrt(fma(a, a, 1.0))));
  return copy_sign(select(a < 0x1p-28, a, log1p_plus(v, select(huge, 1.0, 0.0))), x);
}
GWM_INLINE double acosh(double x) {
  const bool huge = x > 0x1p28;
  const double t = x - 1.0;
  const double y = log1p_plus(select(huge, t, t + sqrt(t * (t + 2.0))), select(huge, 1.0, 0.0));
  return select(x >= 1.0, select(x == 1.0, 0.0, y), kNan<double>);
}
GWM_INLINE double atanh(double x) {
  const double a = abs(x);
  return copy_sign(select(a < 0x1p-28, a, 0.5 * log1p_plus(2.0 * a / (1.0 - a), 0.0)), x);
}

// ---- cube roots and norms -----------------------------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE double cbrt(double x) {
  const double magnitude = abs(x);
  const bool tiny = magnitude < 0x1p-900;                                        // the cube must keep all its bits
  const double a = select(tiny, magnitude * 0x1p300, magnitude);
  const double y = exp2_medium(log_medium(a) * (kLog2ED / 3.0));                  // 30 bits
  const Double2 y2 = product(y, y), y3 = product(y2.high, y);
  const double excess = (y3.high - a) + fma(y2.low, y, y3.low);                  // y^3 - a
  const double root = y - excess / (3.0 * y2.high);
  return select((x == 0.0) | !is_finite(x), x, copy_sign(select(tiny, root * 0x1p-100, root), x));
}
GWM_INLINE double rcbrt(double x) {
  const double magnitude = abs(x);
  const double scale = select(magnitude < 0x1p-300, 0x1p300, select(magnitude > 0x1p300, 0x1p-300, 1.0));
  const double back = select(magnitude < 0x1p-300, 0x1p100, select(magnitude > 0x1p300, 0x1p-100, 1.0));
  const double a = magnitude * scale;
  const double y = exp2_medium(log_medium(a) * (kLog2ED / -3.0));
  const Double2 y2 = product(y, y), y3 = product(y2.high, y), one = product(y3.high, a);
  const double missing = ((1.0 - one.high) - one.low) - a * fma(y2.low, y, y3.low);  // 1 - a y^3
  const double root = fma(y * (1.0 / 3.0), missing, y) * back;
  return copy_sign(select(x == 0.0, kInf<double>, select(magnitude == kInf<double>, 0.0, root)), x);
}

// x^2 + y^2 + z^2 + w^2 = (high + low) * 2^(2 e). With the largest magnitude scaled to [0.75, 1.5), nothing overflows and what underflows does not count.
struct SquareSum { Double2 sum; double e; bool infinite, zero; };
GWM_INLINE SquareSum sum_of_squares(double x, double y, double z, double w) {
  const double ax = abs(x), ay = abs(y), az = abs(z), aw = abs(w);
  constexpr double inf = kInf<double>;
  const bool infinite = (ax == inf) | (ay == inf) | (az == inf) | (aw == inf);
  // NaN reaches the result through the sum.
  const double m1 = max_or_second(ax, ay), m2 = max_or_second(az, aw), m = max_or_second(m1, m2);
  const bool ordinary = (m > 0.0) & (m < inf);
  const double e = exponent75(select(ordinary, m, 1.0));
  const double f1 = power_of_two_exact(round_even(e * -0.5)), f2 = power_of_two_exact(-e - round_even(e * -0.5));
  const Double2 a = product(x * f1 * f2, x * f1 * f2), b = product(y * f1 * f2, y * f1 * f2), c = product(z * f1 * f2, z * f1 * f2), d = product(w * f1 * f2, w * f1 * f2);
  const double s1 = a.high + b.high, t1 = s1 - a.high, r1 = (a.high - (s1 - t1)) + (b.high - t1);
  const double s2 = c.high + d.high, t2 = s2 - c.high, r2 = (c.high - (s2 - t2)) + (d.high - t2);
  const double s = s1 + s2, t = s - s1, r = (s1 - (s - t)) + (s2 - t);
  return {{s, r + (r1 + r2 + ((a.low + b.low) + (c.low + d.low)))}, e, infinite, m == 0.0};
}
GWM_INLINE double norm(double x, double y, double z, double w) {
  const SquareSum q = sum_of_squares(x, y, z, w);
  const double root = sqrt(q.sum.high);
  const double corrected = root + (fma(-root, root, q.sum.high) + q.sum.low) / (2.0 * root);
  return select(q.infinite, kInf<double>, select(q.zero & (q.sum.high == 0.0), 0.0, scale_by_power(corrected, q.e)));
}
GWM_INLINE double reciprocal_root(Double2 a) {
  const double y = rsqrt_normal(a.high);
  const Double2 square = product(y, y);
  const double missing = fma(-a.high, square.high, 1.0) - fma(a.high, square.low, a.low * square.high);  // 1 - a y^2
  return fma(missing * 0.5, y, y);
}
GWM_INLINE double reciprocal_norm(double x, double y, double z, double w) {
  const SquareSum q = sum_of_squares(x, y, z, w);
  const double s = q.sum.high, corrected = reciprocal_root(q.sum);
  return select(q.infinite, 0.0, select(q.zero & (s == 0.0), kInf<double>, scale_by_power(corrected, -q.e)));
}
GWM_INLINE double hypot(double x, double y) { return norm(x, y, 0.0, 0.0); }
GWM_INLINE double rhypot(double x, double y) { return reciprocal_norm(x, y, 0.0, 0.0); }
GWM_INLINE double norm3d(double x, double y, double z) { return norm(x, y, z, 0.0); }
GWM_INLINE double rnorm3d(double x, double y, double z) { return reciprocal_norm(x, y, z, 0.0); }
GWM_INLINE double norm4d(double x, double y, double z, double w) { return norm(x, y, z, w); }
GWM_INLINE double rnorm4d(double x, double y, double z, double w) { return reciprocal_norm(x, y, z, w); }

// ---- error functions ------------------------------------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE double scaled_erfc(double a) {  // e^(a^2) erfc(a), a >= 0
  const double t = 1.0 / fma(a, 0.5, 1.0);
  const int64_t i = int64_t(min_or_second(t * 8.0, 7.0));
  const double y = t * piecewise(t - (double(i) + 0.5) * 0.125, i, kErfcxPiecesD);
  // A relative error of t shows up in the result 1 + 1.3 t times as large. That error is 1 - t (1 + a/2).
  const double missing = fma(a * -0.5, t, 1.0 - t);
  return select(a < 0x1p60, fma(y * missing, fma(t, 1.3, 1.0), y), y);
}
// y e^(factor a^2) 2^shift, |factor| = 1 or 1/2.
GWM_INLINE double times_exp_of_square(double y, double a, double factor, double shift = 0.0) {
  const double cut = min_or_second(a, 60.0);
  const Double2 s = product(cut, cut);
  const Reduced x = reduce_by_ln2(max_or_second(min_or_second(s.high * factor, 760.0), -750.0));
  const Double2 e = expm1_reduced({x.r.high, x.r.low + s.low * factor});
  return scale_by_power(fma(y, e.high + e.low, y), x.n + shift);
}
GWM_INLINE Double2 erf_centre(double x) {  // |x| < 1
  const double shifted = fma(x, x, -0.5);
  const Double2 lead = product(x, kErfCentreD);
  return add_ordered(lead.high, fma(horner(shifted, kErfCentreTailD), shifted * x, lead.low));
}
GWM_INLINE double erfc(double x) {
  const double a = abs(x), y = times_exp_of_square(scaled_erfc(a), a, -1.0);
  const Double2 e = erf_centre(x), small = add_ordered(1.0, -e.high);
  return select(is_nan(x), x, select(a < 0.5, small.high + (small.low - e.low), select(x < 0.0, 2.0 - y, y)));
}
GWM_INLINE double erfcx(double x) {
  const double a = abs(x), y = scaled_erfc(a);
  return select(is_nan(x), x, select(x < 0.0, times_exp_of_square(2.0, a, 1.0) - y, y));
}
GWM_INLINE double erf(double x) {
  const double a = abs(x);
  const double large = 1.0 - times_exp_of_square(scaled_erfc(a), a, -1.0);
  return select(is_nan(x), x, copy_sign(select(a < 1.0, value(erf_centre(a)), large), x));
}
GWM_INLINE double normcdf(double x) {     // erfc(-x / sqrt 2) / 2
  constexpr double kSqrtHalf = 0x1.6a09e667f3bcdp-1;
  const double a = abs(x), y = times_exp_of_square(scaled_erfc(a * kSqrtHalf), a, -0.5, -1.0);
  const Double2 e = erf_centre(x * kSqrtHalf), small = add_ordered(1.0, e.high);
  return select(is_nan(x), x, select(a < 0.7, 0.5 * (small.high + (small.low + e.low)), select(x > 0.0, 1.0 - y, y)));
}

// The y >= 0 with erf(y) = p and erfc(y) = q, for p + q = 1 where each is exact while it is the smaller one: 30 bits from a polynomial, then a step of Newton's method on
// erf or erfc with a correction of second order.
GWM_INLINE double inverse_erf_f64(double p, double q) {
  constexpr double kSegments = 8 / 10.25, kHalfRootPi = 0x1.c5bf891b4ef6bp-1;
  const double s = sqrt(max_or_second(0.0, -(log_medium(q) + log_medium(1.0 + p))));
  const int64_t i = int64_t(min_or_second(s * kSegments, 7.0));
  const double near = piecewise(s - (double(i) + 0.5) * (1 / kSegments), i, kInverseErfD), t = s - 18.875;
  const double start = p * select(s < 10.25, near, fma(horner(t, kInverseErfFarTailD), t, kInverseErfFarD));
  const double growth = times_exp_of_square(1.0, start, 1.0, -64.0);            // e^(start^2) 2^-64, where q has room for the factor 2^64
  const Double2 e = erf_centre(start);
  const double below = ((p - e.high) - e.low) * (growth * 0x1p64), above = scaled_erfc(start) - (q * 0x1p64) * growth;
  const double u = select(p < 0.7, below, above) * kHalfRootPi;
  const double y = start + fma(start * u, u, u);
  return select(q > 0.0, y, select(q == 0.0, kInf<double>, kNan<double>));
}
GWM_INLINE double erfinv(double x) {
  const double a = abs(x);
  return copy_sign(inverse_erf_f64(a, 1.0 - a), x);
}
GWM_INLINE double erfcinv(double x) {
  const bool upper = x > 1.0;
  const double q = select(upper, 2.0 - x, x);
  return flip_sign_if(upper, inverse_erf_f64(1.0 - q, q));
}
GWM_INLINE double normcdfinv(double x) {  // -sqrt(2) erfcinv(2 x)
  constexpr double kRoot2 = 0x1.6a09e667f3bcdp+0;
  const bool upper = x > 0.5;
  const double tail = select(upper, 1.0 - x, x), y = kRoot2 * inverse_erf_f64(fma(tail, -2.0, 1.0), 2.0 * tail);
  return flip_sign_if(!upper & (x != 0.5), y);
}

// ---- integer powers -----------------------------------------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE double powi(double x, int32_t n) { return pow(x, double(n)); }
GWM_INLINE float powif(float x, int32_t n) { return float(pow(double(x), double(n))); }

}  // namespace gwm
