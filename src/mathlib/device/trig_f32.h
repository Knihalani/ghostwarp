// trig_f32.h - fp32 trigonometric functions of an argument in radians.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

// ---- arguments beyond the range of the fast reduction ------------------------------------------------------------------------------------------------------

struct Quadrant { double r; int32_t n; };  // x = n * pi/2 + r (mod 2 pi), |r| <= pi/4

// Payne-Hanek: multiply by as many digits of 2/pi as matter for the result modulo 4. Any finite x with |x| >= 2^-2.
GWM_INLINE Quadrant reduce_large(float x) {
  const int32_t bits = to_bits(x);
  const int32_t exponent = (bits >> 23) & 255;
  const double f = double((bits & 0x7fffff) | 0x800000);  // |x| = f * 2^(exponent - 150)
  static constexpr double kTwoOverPi[16] = {               // digits in base 2^24: 2/pi = sum of digit[k] * 2^(-24 (k + 1)). Products with f are exact
      0xA2F983p0, 0x6E4E44p0, 0x1529FCp0, 0x2757D1p0, 0xF534DDp0, 0xC0DB62p0, 0x95993Cp0, 0x439041p0,
      0xFE5163p0, 0xABDEBBp0, 0xC561B7p0, 0x246E3Ap0, 0x424DD2p0, 0xE00649p0, 0x2EEA09p0, 0xD1921Cp0};
  // Digit k contributes f * digit * 2^(exponent - 150 - 24 (k + 1)). Multiples of 4 do not matter: skip digits whose unit is at least 4 (2^2).
  const int32_t shift = exponent - 150 - 24;           // power of two of digit 0's unit
  const int32_t skip = select(shift >= 2, (shift - 2) / 24 + 1, 0);
  const int32_t base = shift - 24 * skip;                // in [-22, 1] if digits were skipped
  const double unit = from_bits(int64_t(base + 1023) << 52);
  const double p0 = f * table(kTwoOverPi, int64_t(skip)) * unit;
  const double p1 = f * table(kTwoOverPi, int64_t(skip + 1)) * (unit * 0x1p-24);
  const double p2 = f * table(kTwoOverPi, int64_t(skip + 2)) * (unit * 0x1p-48);
  const double p3 = f * table(kTwoOverPi, int64_t(skip + 3)) * (unit * 0x1p-72);
  const double p4 = f * table(kTwoOverPi, int64_t(skip + 4)) * (unit * 0x1p-96);
  // Remove multiples of 4 from the two leading products, exactly.
  const double q0 = p0 - 4.0 * truncate(p0 * 0.25);
  const double q1 = p1 - 4.0 * truncate(p1 * 0.25);
  const double sum = q0 + q1;                            // < 8, both are multiples of 2^(base - 24): exact
  const double n = round_even(sum + p2);
  const double fraction = ((sum - n) + p2) + (p3 + p4);  // can be as small as 2^-30; the digits left out contribute less than 2^-70
  const double r = fraction * 0x1.921fb54442d18p+0;
  const int32_t quadrant = int32_t(n);
  const bool negative = bits < 0;
  return {flip_sign_if(negative, r), select(negative, -quadrant, quadrant)};
}
GWM_INLINE double sin_kernel(double r) {  // |r| <= pi/4, error below 2^-45
  static constexpr double kPoly[] = {-0x1.5555554c6faefp-3, 0x1.11110869580ebp-7, -0x1.a00f7e7d07d3ap-13, 0x1.6cd1cdbb6a6dbp-19};
  const double s = r * r;
  return fma(r * s, horner(s, kPoly), r);
}
GWM_INLINE double cos_kernel(double r) {
  static constexpr double kPoly[] = {-0x1.ffffffffe9865p-2, 0x1.55555545c24a9p-5, -0x1.6c16b346d5c9dp-10, 0x1.a00eb8b17e9bp-16, -0x1.23c951426p-22};
  const double s = r * r;
  return fma(s, horner(s, kPoly), 1.0);
}
// sin(x + quarter_turns * pi/2) for large, infinite or NaN x.
GWM_INLINE float sin_shifted_large(float x, int32_t quarter_turns) {
  const Quadrant q = reduce_large(x);
  const int32_t n = q.n + quarter_turns;
  const double v = select((n & 1) != 0, cos_kernel(q.r), sin_kernel(q.r));
  return select(is_finite(x), float(flip_sign_if((n & 2) != 0, v)), kNan<float>);
}
GWM_INLINE float sin_large(float x) { return sin_shifted_large(x, 0); }
GWM_INLINE float cos_large(float x) { return sin_shifted_large(x, 1); }
GWM_INLINE float tan_large(float x) {
  const Quadrant q = reduce_large(x);
  const double s = sin_kernel(q.r), c = cos_kernel(q.r);
  const bool odd = (q.n & 1) != 0;
  return select(is_finite(x), float(select(odd, -c, s) / select(odd, s, c)), kNan<float>);
}
GWM_SLOW_PATH1(float, sin_large, float)
GWM_SLOW_PATH1(float, cos_large, float)
GWM_SLOW_PATH1(float, tan_large, float)

// ---- reduction by multiples of pi or pi/2 -----------------------------------------------------------------------------------------------------------------------

inline constexpr float kOneOverPi = 0x1.45f306p-2f, kTwoOverPiF = 0x1.45f306p-1f;
inline constexpr float kPi1 = 0x1.921fb4p+1f, kPi2 = 0x1.4442dp-23f, kPi3 = 0x1.846988p-47f;  // pi = kPi1 + kPi2 + kPi3 + O(2^-73)
inline constexpr float kToInteger = 0x1.8p23f;  // adding it leaves the nearest integer in the low mantissa bits

struct Turn { float r, low; };  // r - low = x - q pi. `low` is about as large as the rounding error of r.
GWM_INLINE Turn subtract_multiple_of_pi(float x, float q) { return {fma(q, -kPi2, fma(q, -kPi1, x)), q * kPi3}; }
GWM_INLINE Turn subtract_multiple_of_half_pi(float x, float q) { return {fma(q, -0.5f * kPi2, fma(q, -0.5f * kPi1, x)), q * (0.5f * kPi3)}; }
// Sine for |r| <= pi/2.
GWM_INLINE float sin_half_turn(Turn turn) {
  constexpr float kFirst = 0x1.55554cp-3f;
  static constexpr float kTail[] = {-0x1.110edap-7f, 0x1.9f70f2p-13f, -0x1.5dc93ep-19f};
  const float r = turn.r, s = r * r;
  // Near pi/2 the difference r - sin(r) is as large as the result: its leading term must not be rounded twice.
  const float relative = fma(s, kFirst, horner(s, kTail) * s * s);
  return r - fma(relative, r, turn.low);  // -0 for r = -0, thanks to the signs
}

inline constexpr float kFastPi = 0x1p17f, kFastHalfPi = 0x1p16f;  // largest |x| of the two reductions

GWM_INLINE float sinf(float x) {
  const float t = fma(x, kOneOverPi, kToInteger);
  const float y = flip_sign_by_parity(sin_half_turn(subtract_multiple_of_pi(x, t - kToInteger)), to_bits(t));
  return or_sin_large(!(abs(x) <= kFastPi), y, x);
}
// cos(x) = sin(x + pi/2): reduce to the nearest odd multiple of pi/2.
GWM_INLINE float cosf(float x) {
  const float t = fma(x, kOneOverPi, -0.5f) + kToInteger;
  const float y = flip_sign_by_parity(sin_half_turn(subtract_multiple_of_pi(x, (t - kToInteger) + 0.5f)), ~to_bits(t));
  return or_cos_large(!(abs(x) <= kFastPi), y, x);
}

GWM_INLINE void sincosf(float x, float* sine, float* cosine) {
  static constexpr float kSin[] = {0x1.555552p-3f, -0x1.110be2p-7f, 0x1.9ab184p-13f};
  static constexpr float kCos[] = {1.0f, -0.5f, 0x1.555554p-5f, -0x1.6c129cp-10f, 0x1.9bc5f6p-16f};
  const float t = fma(x, kTwoOverPiF, kToInteger);
  const int32_t n = to_bits(t);
  const Turn turn = subtract_multiple_of_half_pi(x, t - kToInteger);
  const float r = turn.r, s = r * r;
  const float a = r - fma(horner(s, kSin) * s, r, turn.low), b = horner(s, kCos);  // sine and cosine of r
  const bool odd = (n & 1) != 0, rare = !(abs(x) <= kFastHalfPi);
  *sine = or_sin_large(rare, flip_sign_by_parity(select(odd, b, a), n >> 1), x);
  *cosine = or_cos_large(rare, flip_sign_by_parity(select(odd, a, b), (n + 1) >> 1), x);
}

GWM_INLINE float tanf(float x) {
  static constexpr float kPoly[] = {0x1.5554dep-2f, 0x1.112deap-3f, 0x1.b5851ep-5f, 0x1.90729cp-6f, 0x1.9684f4p-9f, 0x1.33e7aap-7f};
  const float t = fma(x, kTwoOverPiF, kToInteger);
  const Turn turn = subtract_multiple_of_half_pi(x, t - kToInteger);
  const float r = turn.r - turn.low, s = r * r;
  const float p = fma(horner(s, kPoly) * s, r, r);  // tan(r)
  const bool odd = (to_bits(t) & 1) != 0;           // tan(r + pi/2) = -1 / tan(r)
  const float y = select(odd, -1.0f, p) / select(odd, p, 1.0f);
  return or_tan_large(!(abs(x) <= kFastHalfPi), y, x);
}

}  // namespace gwm
