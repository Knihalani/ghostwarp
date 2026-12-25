// approx.h - shorter versions of a few functions for launches that allow GW_CONTRACT_APPROX_MATH. Used with AVX-512 only: they start from its 14-bit estimates. Their
// errors, over all arguments, are in the last column of error_table.inc.
#pragma once
#include "mathlib/device/ops.h"

#define GWM_APPROX_LIST(X) X(rcpf) X(rsqrtf) X(sqrtf)

#ifdef GW_MATH_BITCODE
extern "C" {
__attribute__((const, nothrow)) float gwop_reciprocal14_f32(float);       // vrcp14ps
__attribute__((const, nothrow)) float gwop_reciprocal_root14_f32(float);  // vrsqrt14ps
}

namespace gwm::approx {

GWM_INLINE float rcpf(float x) {
  const float y = gwop_reciprocal14_f32(x), e = fma(-x, y, 1.0f);
  return select(abs(e) < 0.5f, fma(e, y, y), y);        // the estimate is already right for zero and infinite x
}
GWM_INLINE float rsqrtf(float x) {
  const float y = gwop_reciprocal_root14_f32(x), e = fma(-x * y, y, 1.0f);
  return select(abs(e) < 0.5f, fma(e * 0.5f, y, y), y);
}
GWM_INLINE float sqrtf(float x) {
  const float y = gwop_reciprocal_root14_f32(x), s = x * y, e = fma(-s, y, 1.0f);  // relative to 1, where x - s^2 would underflow for small x
  return select((x == 0.0f) | (x == kInf<float>), x, fma(e * 0.5f, s, s));
}

}  // namespace gwm::approx
#endif
