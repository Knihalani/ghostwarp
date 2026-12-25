// tail_f32.h - fp32 functions that compute in fp64: exp10, expm1, log1p, inverse hyperbolic functions, error functions, the normal distribution, gamma.
//
// Two fp64 registers of plain polynomial arithmetic cost about as much as one fp32 register of careful double-float arithmetic, and the result is wrong by little more than the
// final rounding.
#pragma once
#include "mathlib/device/ops.h"
#include "mathlib/device/tables_tail_f32.h"
#include "mathlib/device/trig_f64.h"

namespace gwm {

inline constexpr double kLog2ED = 0x1.71547652b82fep+0, kLn2InD = 0x1.62e42fefa39efp-1, kPiD = 0x1.921fb54442d18p+1;

// ---- building blocks ----------------------------------------------------------------------------------------------------------------------------------------------

struct PowerOfTwo { double scale, tail; };  // 2^y = scale * (1 + tail)
// y is cut to [-1000, 1000], where the result is far outside fp32. NaN stays.
GWM_INLINE PowerOfTwo power_of_two(double y) {
  y = min_or_second(1000.0, y);
  y = max_or_second(-1000.0, y);
  const double t = y + 0x1.8p52, r = y - (t - 0x1.8p52);  // the integer part of y is in the low bits of t
  return {from_bits(int64_t(uint64_t(to_bits(t) + 1023) << 52)), horner(r, kExp2TailD) * r};
}
GWM_INLINE double exp2_medium(double y) {
  const PowerOfTwo p = power_of_two(y);
  return fma(p.scale, p.tail, p.scale);
}
// log(1 + x), about 37 bits; exact zeros and signs of zero are up to the caller.
GWM_INLINE double log1p_medium(double x) {
  const double u = 1.0 + x, e = exponent75(u);
  const double r = select(e == 0.0, x, mantissa75(u) - 1.0);
  return fma(e, kLn2InD, fma(horner(r, kLog1pShortD), r * r, r));
}
GWM_INLINE double log_medium(double x) {
  const double r = mantissa75(x) - 1.0;
  return fma(exponent75(x), kLn2InD, fma(horner(r, kLog1pShortD), r * r, r));
}
// Polynomial number i of a table with one row per degree.
template <int D> GWM_INLINE double piecewise(double x, int64_t i, const double (&c)[D][8]) {
  double p = table(c[D - 1], i);
#pragma clang loop unroll(full)
  for (int k = D - 2; k >= 0; k--) p = fma(p, x, table(c[k], i));
  return p;
}

// ---- exponentials and logarithms ----------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE float exp10f(float x) { return float(exp2_medium(double(x) * 0x1.a934f0979a371p+1)); }
GWM_INLINE float expm1f(float x) {
  const PowerOfTwo p = power_of_two(double(x) * kLog2ED);
  return copy_sign(float(fma(p.scale, p.tail, p.scale - 1.0)), x);
}
GWM_INLINE float log1pf(float x) { return copy_sign(float(log1p_medium(x)), x); }
GWM_INLINE float rcbrtf(float x) { return copy_sign(float(exp2_medium(log_medium(abs(x)) * (kLog2ED / -3.0))), x); }

// ---- inverse hyperbolic functions ---------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE float asinhf(float x) {
  const double a = abs(x);
  const double y = log1p_medium(a + a * a / (1.0 + sqrt(fma(a, a, 1.0))));
  return copy_sign(float(select(a == kInf<double>, a, y)), x);
}
GWM_INLINE float acoshf(float x) {
  const double t = double(x) - 1.0;
  return select(x >= 1.0f, float(log1p_medium(t + sqrt(t * (t + 2.0)))), kNan<float>);
}
GWM_INLINE float atanhf(float x) {
  const double a = abs(x);
  return copy_sign(float(0.5 * log1p_medium(2.0 * a / (1.0 - a))), x);
}

// ---- error functions ----------------------------------------------------------------------------------------------------------------------------------------------------

GWM_INLINE double erfcx_positive(double a) {  // e^(a^2) erfc(a) for a >= 0
  const double t = 1.0 / fma(a, 0.5, 1.0);
  return t * horner(t, kErfcxD);
}
GWM_INLINE float erfcf(float x) {
  const double a = abs(x);
  const double y = exp2_medium(a * a * -kLog2ED) * erfcx_positive(a);
  return float(select(x < 0.0f, 2.0 - y, y));
}
GWM_INLINE float erfcxf(float x) {
  const double a = abs(x), y = erfcx_positive(a);
  return float(select(x < 0.0f, 2.0 * exp2_medium(a * a * kLog2ED) - y, y));
}
GWM_INLINE float normcdff(float x) {  // erfc(-x / sqrt 2) / 2
  const double a = abs(x);
  const double y = 0.5 * exp2_medium(a * a * (kLog2ED * -0.5)) * erfcx_positive(a * 0x1.6a09e667f3bcdp-1);
  return float(select(x > 0.0f, 1.0 - y, y));
}

// erfinv(x) = x F(sqrt(-log(1 - x^2))), where one_minus_x2 = 1 - x^2 is known without cancellation.
GWM_INLINE double inverse_erf(double x, double one_minus_x2) {
  constexpr double kSegments = 8 / 10.25;
  const double s = sqrt(max_or_second(0.0, -log_medium(one_minus_x2)));
  const int64_t i = int64_t(min_or_second(s * kSegments, 7.0));
  const double y = x * piecewise(s - (double(i) + 0.5) * (1 / kSegments), i, kInverseErfD);
  return select(one_minus_x2 > 0.0, y, select(one_minus_x2 == 0.0, x * kInf<double>, kNan<double>));
}
GWM_INLINE float erfinvf(float x) {
  const double d = x;
  return float(inverse_erf(d, (1.0 - d) * (1.0 + d)));
}
GWM_INLINE float erfcinvf(float x) {
  const double d = x;
  return float(inverse_erf(1.0 - d, d * (2.0 - d)));
}
GWM_INLINE float normcdfinvf(float x) {
  const double d = x;
  return float(0x1.6a09e667f3bcdp+0 * inverse_erf(fma(d, 2.0, -1.0), 4.0 * d * (1.0 - d)));
}

// ---- gamma --------------------------------------------------------------------------------------------------------------------------------------------------------------------

// Gamma(x) = e^log / divisor for x > 0, by Stirling's series at x + 7.
struct GammaParts { double log, divisor; };
GWM_INLINE GammaParts gamma_parts(double x) {
  const double z = x + 7.0, w = 1.0 / z, w2 = w * w;
  constexpr double kSeries[] = {0x1.5555555555555p-4, -0x1.6c16c16c16c17p-9, 0x1.a01a01a01a01ap-11, -0x1.3813813813814p-11, 0x1.b951e2b18ff23p-11};  // B_2k / (2k (2k - 1))
  constexpr double kHalfLogTwoPi = 0x1.d67f1c864beb5p-1;
  const double log = fma(z - 0.5, log_medium(z) - 1.0, kHalfLogTwoPi - 0.5 + w * horner(w2, kSeries));
  const double product = x * (x + 1.0) * (x + 2.0) * ((x + 3.0) * (x + 4.0)) * ((x + 5.0) * (x + 6.0));
  return {log, product};
}
GWM_INLINE double sin_pi_medium(double x) {
  const double n = round_even(x);
  return flip_sign_if(n * 0.5 != round_even(n * 0.5), sin_half_turn(TurnD{(x - n) * kPiD, 0.0}));
}
GWM_INLINE float tgammaf(float x) {
  const double d = x;
  const bool reflect = x < 0.0f;
  const GammaParts g = gamma_parts(select(reflect, 1.0 - d, d));
  const double y = select(select(reflect, 1.0 - d, d) > 45.0, kInf<double>, exp2_medium(g.log * kLog2ED) / g.divisor);
  const double reflected = select(round_even(d) == d, kNan<double>, kPiD / (sin_pi_medium(d) * y));
  return float(select(reflect, reflected, y));
}
GWM_INLINE float lgammaf(float x) {
  const double d = x;
  const bool reflect = x < 0.0f;
  const double a = select(reflect, 1.0 - d, d);
  const GammaParts g = gamma_parts(a);
  const double large = select(a < 0x1p40, g.log - log_medium(g.divisor), g.log);
  // Near the zeros at 1 and 2: (b - 1) (b - 2) P(b), with b = a or a + 1.
  const bool below = a < 0.5;
  const double b = select(below, a + 1.0, a);
  constexpr double kSegments = 8 / 2.5;
  const int64_t i = int64_t((min_or_second(b, 2.9) - 0.5) * kSegments);
  const double factor = piecewise(b - 0.5 - (double(i) + 0.5) * (1 / kSegments), i, kLgammaD);
  const double small = fma((b - 1.0) * (b - 2.0), factor, 0.0);  // + 0.0 makes the zeros positive
  const double y = select(a < 3.0, select(below, small - log_medium(a), small), large);
  const double reflected = log_medium(kPiD / abs(sin_pi_medium(d))) - y;
  const double result = select(reflect, select(round_even(d) == d, kInf<double>, reflected), y);
  return float(select(abs(x) == kInf<float>, kInf<double>, result));
}

}  // namespace gwm
