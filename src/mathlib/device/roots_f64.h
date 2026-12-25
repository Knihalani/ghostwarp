// roots_f64.h - fp64 reciprocal and roots; fp32 norms, computed in fp64.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

GWM_INLINE double rcp(double x) { return 1.0 / x; }


// 1/sqrt(x) from an integer estimate, see roots_f32.h.
GWM_INLINE double rsqrt_normal(double x) {
  double y = from_bits(0x5fe6eb50c7b537a9 - (to_bits(x) >> 1));  // within 3.5%
  double e = fma(-x * y, y, 1.0);
  y = fma(fma(fma(e, 0.3125, 0.375), e, 0.5), e * y, y);          // e^4 * 35/128: 2^-17
  e = fma(-x * y, y, 1.0);
  y = fma(fma(e, 0.375, 0.5), e * y, y);                          // 2^-50
  const double s = x * y, s_low = fma(x, y, -s);
  e = fma(-s_low, y, fma(-s, y, 1.0));
  return fma(0.5 * y, e, y);
}
GWM_INLINE double rsqrt_rare_f64(double x) {
  const double subnormal = 0x1p54 * rsqrt_normal(x * 0x1p108);
  const double y = select(x == 0.0, copy_sign(kInf<double>, x), subnormal);
  return select(x == kInf<double>, 0.0, select(x >= 0.0, y, kNan<double>));
}
GWM_SLOW_PATH1(double, rsqrt_rare_f64, double)
GWM_INLINE double rsqrt(double x) { return or_rsqrt_rare_f64(is_unusual(x) | sign_bit(x), rsqrt_normal(x), x); }

// ---- fp32 norms: squares are exact in fp64 and cannot overflow ----------------------------------------------------------------------------------------------

GWM_INLINE float hypotf(float x, float y) {
  const double a = x, b = y;
  const float r = float(sqrt(fma(a, a, b * b)));
  return select((abs(x) == kInf<float>) | (abs(y) == kInf<float>), kInf<float>, r);
}
GWM_INLINE float rhypotf(float x, float y) {
  const double a = x, b = y;
  const float r = float(1.0 / sqrt(fma(a, a, b * b)));
  return select((abs(x) == kInf<float>) | (abs(y) == kInf<float>), 0.0f, r);
}
GWM_INLINE double sum_of_squares(float x, float y, float z, float w) {
  const double a = x, b = y, c = z, d = w;
  return fma(a, a, fma(b, b, fma(c, c, d * d)));
}
GWM_INLINE bool any_infinite(float x, float y, float z, float w) {
  constexpr float inf = kInf<float>;
  return (abs(x) == inf) | (abs(y) == inf) | (abs(z) == inf) | (abs(w) == inf);
}
GWM_INLINE float norm4df(float x, float y, float z, float w) {
  return select(any_infinite(x, y, z, w), kInf<float>, float(sqrt(sum_of_squares(x, y, z, w))));
}
GWM_INLINE float rnorm4df(float x, float y, float z, float w) {
  return select(any_infinite(x, y, z, w), 0.0f, float(1.0 / sqrt(sum_of_squares(x, y, z, w))));
}
GWM_INLINE float norm3df(float x, float y, float z) { return norm4df(x, y, z, 0.0f); }
GWM_INLINE float rnorm3df(float x, float y, float z) { return rnorm4df(x, y, z, 0.0f); }

}  // namespace gwm
