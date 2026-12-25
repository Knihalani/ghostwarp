// hyperbolic_f32.h - fp32 sinh, cosh, tanh, and erf, which has the same shape as tanh.
#pragma once
#include "mathlib/device/exp_log_f32.h"
#include "mathlib/device/tables_f32.h"

namespace gwm {

// Half of e^a and of e^-a for 0 <= a <= 100. The even and the odd part of the polynomial for e^r serve both, so no division is needed.
struct HalfExponentials { float up, down; };
GWM_INLINE HalfExponentials half_exponentials(float a) {
  static constexpr float kEven[] = {0x1.fffffcp-2f, 0x1.555864p-5f, 0x1.6ab6ccp-10f};
  static constexpr float kOdd[] = {0x1.55548cp-3f, 0x1.123de4p-7f};
  const float n = round_even(a * kLog2E);
  float r = fma(n, -kLn2High, a);
  r = fma(n, -kLn2Low, r);
  const float s = r * r;
  const float even = horner(s, kEven) * s, odd = fma(horner(s, kOdd) * s, r, r);  // cosh r - 1, sinh r
  return {scale_by_power(1.0f + (even + odd), n - 1.0f), scale_by_power(1.0f + (even - odd), -n - 1.0f)};
}

GWM_INLINE float coshf(float x) {
  const HalfExponentials e = half_exponentials(min_or_second(100.0f, abs(x)));
  return e.up + e.down;
}

GWM_INLINE float sinhf(float x) {
  static constexpr float kPoly[] = {0x1.555598p-3f, 0x1.10f76p-7f, 0x1.ab4288p-13f};
  const float a = abs(x);
  const HalfExponentials e = half_exponentials(min_or_second(100.0f, a));
  const float s = a * a;
  const float small = fma(horner(s, kPoly) * s, a, a);
  return copy_sign(select(a < 1.0f, small, e.up - e.down), x);
}

// Segment of the 32-piece tables: 0 below the first bound, then four per octave. `first` = bits of the bound of segment 1, minus one quarter octave.
GWM_INLINE int32_t segment32(float a, int32_t first) {
  const int32_t i = to_bits(a);
  return (select(i > first, i, first) - first) >> 21;
}

GWM_INLINE float tanhf(float x) {
  const float a = min_or_second(27.0f, abs(x));
  const int32_t i = segment32(a, 0x3de00000);
  const float t = a - table(kTanhCentre, i);
  float p = table(kTanhC5, i);
  p = fma(p, t, table(kTanhC4, i));
  p = fma(p, t, table(kTanhC3, i));
  p = fma(p, t, table(kTanhC2, i));
  p = fma(p, t, table(kTanhC1, i));
  return copy_sign(fma(p, t, table(kTanhC0, i)), x);
}

GWM_INLINE float erff(float x) {
  const float a = min_or_second(13.5f, abs(x));
  const int32_t i = segment32(a, 0x3d600000);
  const float t = a - table(kErfCentre, i);
  float p = table(kErfC5, i);
  p = fma(p, t, table(kErfC4, i));
  p = fma(p, t, table(kErfC3, i));
  p = fma(p, t, table(kErfC2, i));
  // 2/sqrt(pi), the slope at 0, lies 0.49 ulp from its fp32 rounding: add the rest.
  p = fma(p, t, -0x1.f7ac92p-25f) + table(kErfC1, i);
  return copy_sign(fma(p, t, table(kErfC0, i)), x);
}

}  // namespace gwm
