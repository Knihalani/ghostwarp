// exp_log_f32.h - fp32 exponentials and logarithms.
#pragma once
#include "mathlib/device/ops.h"
#include "mathlib/device/tables_f32.h"

namespace gwm {

inline constexpr float kLog2E = 0x1.715476p+0f;
inline constexpr float kLn2High = 0x1.62e43p-1f, kLn2Low = -0x1.05c61p-29f;

// e^x = 2^n * e^r, |r| <= ln(2)/2.
GWM_INLINE float expf(float x) {
  static constexpr float kPoly[] = {1.0f, 1.0f, 0x1.fffffcp-2f, 0x1.55548cp-3f, 0x1.555864p-5f, 0x1.123de4p-7f, 0x1.6ab6ccp-10f};
  // Outside [-105, 100] the result is 0 or inf. The order of operands lets a NaN through.
  x = min_or_second(100.0f, x);
  x = max_or_second(-105.0f, x);
  const float n = round_even(x * kLog2E);
  float r = fma(n, -kLn2High, x);
  r = fma(n, -kLn2Low, r);
  return scale_by_power(horner(r, kPoly), n);
}

// 2^r for |r| <= 1/2.
GWM_INLINE float exp2_centred(float r) {
  static constexpr float kPoly[] = {1.0f, 0x1.62e43p-1f, 0x1.ebfb94p-3f, 0x1.c6af9ep-5f, 0x1.3b681ap-7f, 0x1.5ef4cap-10f, 0x1.179378p-13f};
  return horner(r, kPoly);
}
GWM_INLINE float exp2f(float x) {
  const float r = centred_fraction(x);
  return scale_by_power(exp2_centred(r), x - r);
}

// Logarithms: x = m * 2^e, m in [0.75, 1.5), r = m - 1 is exact.
GWM_INLINE float logf(float x) {
  static constexpr float kPoly[] = {-0x1p-1f, 0x1.5555a6p-2f, -0x1.00004ep-2f, 0x1.9968fp-3f, -0x1.54eb54p-3f,
                                    0x1.28852ep-3f, -0x1.0db586p-3f, 0x1.ad4188p-4f, -0x1.721d3ep-5f};
  const float e = exponent75(x), r = mantissa75(x) - 1.0f;
  return fma(e, kLn2High, fma(horner(r, kPoly), r * r, r));
}

// By table, with r = m c - 1 for a c of five bits near 1 / m, as in exp_log_f64.h: a plain polynomial would miss the bound of 1 ulp near m = 1.5.
GWM_INLINE float log2f(float x) {
  static constexpr float kPoly[] = {-0x1.715476p-1f, 0x1.ec80aap-2f, -0x1.71a8e6p-2f, 0x1.0e1b8cp-2f};
  const float m = mantissa75(x);
  const int32_t i = to_bits(m) >> 19;
  const float r = fma(m, table(kLog2Reciprocal, i), -1.0f);  // exact
  const float whole = exponent75(x) + table(kLog2High, i);   // exact
  return whole + fma(r, kLog2E, fma(horner(r, kPoly), r * r, table(kLog2Low, i)));
}

GWM_INLINE float log10f(float x) {
  static constexpr float kPoly[] = {-0x1.bcb7c6p-3f, 0x1.287a7ep-3f, -0x1.bc9e8p-4f,  0x1.6377ep-4f,
                                    -0x1.2b2448p-4f, 0x1.099a1cp-4f, -0x1.ab639cp-5f, 0x1.8151a6p-6f};
  // log10(2), rounded down: high * e and low * e then have the same sign, so that e = +-inf stays infinite.
  constexpr float kHigh = 0x1.344134p-2f, kLow = 0x1.09f7ap-26f;
  constexpr float kLog10E = 0x1.bcb7b2p-2f, kLog10ELow = -0x1.5b235ep-27f;
  const float e = exponent75(x), r = mantissa75(x) - 1.0f;
  return fma(e, kHigh, fma(r, kLog10E, fma(horner(r, kPoly), r * r, fma(r, kLog10ELow, e * kLow))));
}

}  // namespace gwm
