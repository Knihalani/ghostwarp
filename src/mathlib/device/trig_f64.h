// trig_f64.h - fp64 trigonometric functions, and the fp32 functions of a multiple of pi, which are computed in fp64.
#pragma once
#include "mathlib/device/ops.h"
#include "mathlib/device/tables_f64.h"
#include "mathlib/device/trig_f32.h"

namespace gwm {

// Arguments beyond the fast reduction.
GWM_HOST_PATH1(double, sin_huge, double)
GWM_HOST_PATH1(double, cos_huge, double)

inline constexpr double kFastPiD = 0x1p26;
inline constexpr double kOneOverPiD = 0x1.45f306dc9c883p-2, kToIntegerD = 0x1.8p52;

struct TurnD { double r, low; };  // r - low = x - q pi. `low` is about as large as the rounding error of r.
GWM_INLINE TurnD subtract_multiple_of_pi(double x, double q) {
  return {fma(q, -0x1.1a62633145c06p-53, fma(q, -0x1.921fb54442d18p+1, x)), q * 0x1.c1cd129024e08p-106};
}
GWM_INLINE double sin_half_turn(TurnD turn) {
  const double r = turn.r, s = r * r;
  // Near pi/2 the difference r - sin(r) is as large as the result: its leading term must not be rounded twice.
  const double relative = fma(s, kSinFirstD, horner(s, kSinTailD) * -s * s);
  return r - fma(relative, r, turn.low);  // -0 for r = -0, thanks to the signs
}
GWM_INLINE double sin(double x) {
  const double t = fma(x, kOneOverPiD, kToIntegerD);
  const TurnD turn = subtract_multiple_of_pi(x, t - kToIntegerD);
  return or_sin_huge(!(abs(x) <= kFastPiD), flip_sign_by_parity(sin_half_turn(turn), to_bits(t)), x);
}
GWM_INLINE double cos(double x) {
  const double t = fma(x, kOneOverPiD, -0.5) + kToIntegerD;
  const TurnD turn = subtract_multiple_of_pi(x, (t - kToIntegerD) + 0.5);
  return or_cos_huge(!(abs(x) <= kFastPiD), flip_sign_by_parity(sin_half_turn(turn), ~to_bits(t)), x);
}
GWM_INLINE void sincos(double x, double* sine, double* cosine) {
  *sine = sin(x);
  *cosine = cos(x);
}

// sin(pi x) and cos(pi x) for fp32: x - n/2 is exact, the rest is fp64.
struct SinCosPi { double sine, cosine; int32_t n; };
GWM_INLINE SinCosPi sincos_pi_quadrant(float x) {
  const float reduced = select(is_finite(x), x - 2.0f * round_even(0.5f * x), kNan<float>);  // in [-1, 1]
  const float n = round_even(2.0f * reduced);
  const double r = double(fma(n, -0.5f, reduced)) * 0x1.921fb54442d18p+1;
  return {sin_kernel(r), cos_kernel(r), int32_t(select(is_finite(x), n, 0.0f))};
}
GWM_INLINE float sinpif(float x) {
  const SinCosPi q = sincos_pi_quadrant(x);
  const float y = float(flip_sign_if((q.n & 2) != 0, select((q.n & 1) != 0, q.cosine, q.sine)));
  return select(y == 0.0f, copy_sign(y, x), y);  // integers give a zero with the sign of x
}
GWM_INLINE float cospif(float x) {
  const SinCosPi q = sincos_pi_quadrant(x);
  const float y = float(flip_sign_if(((q.n + 1) & 2) != 0, select((q.n & 1) != 0, q.sine, q.cosine)));
  return select(y == 0.0f, 0.0f, y);             // half integers give +0
}
GWM_INLINE void sincospif(float x, float* sine, float* cosine) {
  *sine = sinpif(x);
  *cosine = cospif(x);
}

}  // namespace gwm
