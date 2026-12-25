// roots_f32.h - fp32 reciprocal, roots and powers.
#pragma once
#include "mathlib/device/exp_log_f32.h"
#include "mathlib/device/tables_f32.h"

namespace gwm {

// 1/x and 1/sqrt(x) start from an integer estimate instead of vrcp14ps / vrsqrt14ps. It costs no more, because an addition and an FMA are four times cheaper than
// these instructions, and it makes every step the same on every ISA.

GWM_INLINE float rcp_rare_f32(float x) { return 1.0f / x; }
GWM_SLOW_PATH1(float, rcp_rare_f32, float)

// Correctly rounded: the last step is Markstein's, whose result is the rounded quotient if y is within one ulp. A sweep over all inputs confirms it.
GWM_INLINE float rcpf(float x) {
  float y = from_bits(0x7ef311c7 - to_bits(x));       // within 12.5%
  float e = fma(-x, y, 1.0f);
  const float e2 = e * e;
  y = fma(fma(e2, e + 1.0f, e), y, y);                 // relative error e^4
  e = fma(-x, y, 1.0f);
  y = fma(fma(e, e, e), y, y);
  e = fma(-x, y, 1.0f);
  y = fma(e, y, y);
  return or_rcp_rare_f32(!((abs(x) >= 0x1p-126f) & (abs(x) <= 0x1p126f)), y, x);
}

GWM_INLINE float rsqrt_normal(float x) {
  float y = from_bits(0x5f1ffff9 - (to_bits(x) >> 1));
  y = y * 0.703952253f * fma(-x * y, y, 2.38924456f);  // within 2^-10.6
  const float s = x * y;
  const float e = fma(-s, y, 1.0f);
  return fma(fma(e, 0.375f, 0.5f), e * y, y);
}
GWM_INLINE float rsqrt_rare_f32(float x) {
  const float subnormal = 0x1p24f * rsqrt_normal(x * 0x1p48f);
  const float y = select(x == 0.0f, copy_sign(kInf<float>, x), subnormal);
  return select(x == kInf<float>, 0.0f, select(x >= 0.0f, y, kNan<float>));
}
GWM_SLOW_PATH1(float, rsqrt_rare_f32, float)
GWM_INLINE float rsqrtf(float x) { return or_rsqrt_rare_f32(is_unusual(x) | sign_bit(x), rsqrt_normal(x), x); }

GWM_INLINE float sqrtf(float x) { return sqrt(x); }

GWM_INLINE float cbrtf(float x) {
  static constexpr float kInverseRoot[] = {0x1.d68c3ep+0f, -0x1.b8a216p+0f, 0x1.5c6086p+0f, -0x1.278666p-1f, 0x1.9760b4p-4f};  // m^(-1/3)
  static constexpr float kPower[4] = {1.0f, 0x1.965feap-1f, 0x1.428a3p-1f, 0.0f};                                        // 2^(-r/3)
  const float a = abs(x);
  const float m = mantissa75(a), e = exponent75(a);
  const float q = round_even(fma(e, 0x1.555556p-2f, -0x1.555556p-2f));  // e = 3 q + r, r in {0, 1, 2}
  const float r = fma(q, -3.0f, e);
  const float y = horner(m, kInverseRoot) * table(kPower, int32_t(r));
  const float scaled = scale_by_power(m, r), y2 = y * y;
  float c = scaled * y2;                                 // close to the root of `scaled`; one Newton step with an exact residual
  const float c2 = c * c, c2_low = fma(c, c, -c2);
  const float residual = fma(c2_low, c, fma(c2, c, -scaled));
  c = fma(residual * y2, -0x1.555556p-2f, c);
  const float y3 = copy_sign(scale_by_power(c, q), x);
  return select(x + x == x, x, y3);                       // 0 and inf
}

// ---- pow -----------------------------------------------------------------------------------------------------------------------------------------------------------

// x^y = 2^(y log2 x) with log2 x as an unevaluated sum of two floats. For x >= 0 (0, subnormal and inf included) and finite y != 0.
GWM_INLINE float pow_positive(float x, float y) {
  constexpr float kLog2EHigh = 0x1.715476p+0f, kLog2ELow = 0x1.4ae0cp-26f;
  static constexpr float kPoly[] = {-0x1.715474p-1f, 0x1.ec7098p-2f, -0x1.71a0aap-2f, 0x1.27c0a2p-2f};
  const float e = exponent75(x), m = mantissa75(x);
  const int32_t i = to_bits(m) >> 18;
  const float r = fma(m, table(kPowReciprocal, i), -1.0f);  // exact
  const float whole = e + table(kPowLogHigh, i);            // exact
  const float p1 = r * kLog2EHigh, p1_low = fma(r, kLog2ELow, fma(r, kLog2EHigh, -p1));
  const float rest = fma(horner(r, kPoly), r * r, table(kPowLogLow, i));
  const float t = p1 + rest, t_low = (p1 - t) + rest;
  const float high = whole + t, low = (t - (high - whole)) + (p1_low + t_low);
  const float product = y * high, product_low = fma(y, low, fma(y, high, -product));
  const float f = centred_fraction(product), n = product - f;
  const float fraction = select(abs(product) < 256.0f, f + product_low, 0.0f);
  return scale_by_power(exp2_centred(fraction), n);
}
// Every argument, with the special cases of C's pow.
GWM_INLINE float pow_any_f32(float x, float y) {
  const float a = abs(x), inf = kInf<float>;
  float z = pow_positive(a, y);
  // Negative base: NaN unless y is an integer; odd integers keep the sign. Infinite and zero bases accept any y.
  const float half = y * 0.5f;
  const bool integer = round_even(y) == y, even = round_even(half) == half;
  const float integral = select(even, z, -z);
  const float other = select(a + a == a, z, kNan<float>);
  z = select(sign_bit(x), select(integer, integral, other), z);
  const bool grows = (a > 1.0f) == (y > 0.0f);
  const float at_infinity = select(a == 1.0f, 1.0f, select(grows, inf, 0.0f));
  z = select(abs(y) == inf, at_infinity, z);
  z = select(is_nan(x) | is_nan(y), x + y, z);
  return select((y == 0.0f) | (x == 1.0f), 1.0f, z);
}
GWM_SLOW_PATH2(float, pow_any_f32, float, float)
GWM_INLINE float powf(float x, float y) { return or_pow_any_f32(is_unusual(x) | is_unusual(y) | sign_bit(x), pow_positive(x, y), x, y); }

}  // namespace gwm
