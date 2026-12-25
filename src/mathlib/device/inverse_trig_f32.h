// inverse_trig_f32.h - fp32 asin, acos, atan, atan2.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

inline constexpr float kHalfPiHigh = 0x1.921fb6p+0f, kHalfPiLow = -0x1.777a5cp-25f;
inline constexpr float kPiHigh = 0x1.921fb6p+1f, kPiLow = -0x1.777a5cp-24f;

// atan(z) for 0 <= z <= 1
GWM_INLINE float atan_unit(float z) {
  static constexpr float kPoly[] = {-0x1.5554dcp-2f, 0x1.9978ecp-3f, -0x1.230a94p-3f, 0x1.b4deb2p-4f,
                                    -0x1.3550e4p-4f, 0x1.61eed6p-5f, -0x1.0c1814p-6f, 0x1.7ea732p-9f};
  const float s = z * z;
  return fma(horner(s, kPoly) * s, z, z);
}

GWM_INLINE float atanf(float x) {
  const float a = abs(x);
  const bool invert = a > 1.0f;  // atan(a) = pi/2 + atan(-1/a)
  const float z = select(invert, -1.0f, a) / select(invert, a, 1.0f);
  const float y = atan_unit(z);
  return copy_sign(select(invert, (y + kHalfPiLow) + kHalfPiHigh, y), x);
}

GWM_INLINE float atan2f(float y, float x) {
  const float ax = abs(x), ay = abs(y);
  const bool swap = ay > ax;
  const float low = select(swap, ax, ay), high = select(swap, ay, ax);
  float q = low / high;
  q = select(low == high, 1.0f, q);    // inf / inf
  q = select(high == 0.0f, low, q);    // 0 / 0
  float angle = atan_unit(q);
  angle = select(swap, (kHalfPiHigh - angle) + kHalfPiLow, angle);
  angle = select(sign_bit(x), (kPiHigh - angle) + kPiLow, angle);
  return copy_sign(angle, y);
}

// (asin(s) - s) / s as a function of s^2, 0 <= s <= 1/2
GWM_INLINE float asin_tail(float z) {
  static constexpr float kPoly[] = {0x1.5555c8p-3f, 0x1.330204p-4f, 0x1.747bbap-5f, 0x1.8c3e2cp-6f, 0x1.595c88p-5f};
  return horner(z, kPoly) * z;
}

// For |x| > 1/2: asin(x) = pi/2 - 2 asin(sqrt((1 - x) / 2)).
GWM_INLINE float asinf(float x) {
  const float a = abs(x);
  const bool big = a > 0.5f;
  const float z = select(big, fma(a, -0.5f, 0.5f), a * a);
  const float s = select(big, sqrt(z), a);
  const float tail = asin_tail(z);
  const float small = fma(tail, s, s);
  // 2 asin(s) - kHalfPiLow is rounded once; its difference from pi/2 is then exact or has an error far below the result.
  const float large = kHalfPiHigh - fma(s, 2.0f, fma(tail * s, 2.0f, -kHalfPiLow));
  return copy_sign(select(big, large, small), x);
}

GWM_INLINE float acosf(float x) {
  const float a = abs(x);
  const bool big = a > 0.5f;
  const float z = select(big, fma(a, -0.5f, 0.5f), a * a);
  const float s = select(big, sqrt(z), a);
  const float y = fma(asin_tail(z), s, s);
  const float small = kHalfPiHigh - (copy_sign(y, x) - kHalfPiLow);
  const float twice = y + y;
  return select(big, select(sign_bit(x), kPiHigh - twice, twice), small);
}

}  // namespace gwm
