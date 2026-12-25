// exact.h - functions with exact or correctly rounded results, for both precisions.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

// ---- exponent and mantissa ---------------------------------------------------------------------------------------------------------------------------------

// Fields of a finite nonzero x: |x| = mantissa * 2^exponent with mantissa in [0.5, 1).
template <class T> struct Fraction { T mantissa; Int<T> exponent; };
template <class T> GWM_INLINE Fraction<T> split_half(T x) {
  constexpr int kShift = Format<T>::kMantissaBits;
  constexpr int kLift = kShift + 2;
  const bool tiny = abs(x) < Format<T>::kMinNormal;
  const Int<T> i = to_bits(select(tiny, x * T(Int<T>(1) << kLift), x));
  const Int<T> field = (i >> kShift) & (2 * Format<T>::kBias + 1);
  const Int<T> half = Int<T>(Format<T>::kBias - 1);
  const T mantissa = from_bits(Int<T>((i & ~(Int<T>(2 * Format<T>::kBias + 1) << kShift)) | (half << kShift)));
  return {mantissa, field - half - select(tiny, Int<T>(kLift), Int<T>(0))};
}
template <class T> GWM_INLINE bool is_zero_or_not_finite(T x) { return (x == T(0)) | !is_finite(x); }

template <class T> GWM_INLINE T frexp_mantissa(T x) { return select(is_zero_or_not_finite(x), x, split_half(x).mantissa); }
template <class T> GWM_INLINE int32_t frexp_exponent(T x) { return select(is_zero_or_not_finite(x), 0, int32_t(split_half(x).exponent)); }
template <class T> GWM_INLINE int32_t integer_logb(T x) {
  const int32_t finite = int32_t(split_half(x).exponent) - 1;
  const int32_t special = select(abs(x) == kInf<T>, INT32_MAX, INT32_MIN);  // INT_MIN for 0 and NaN
  return select(is_zero_or_not_finite(x), special, finite);
}
template <class T> GWM_INLINE T float_logb(T x) {
  const T special = select(x == T(0), -kInf<T>, abs(x));
  return select(is_zero_or_not_finite(x), special, T(split_half(x).exponent - 1));
}
// x * 2^n with one rounding.
template <class T> GWM_INLINE T load_exponent(T x, int32_t n) {
  constexpr int32_t kLimit = 5 * Format<T>::kBias;  // enough to take the smallest number to inf and the largest to 0
  const int32_t k = select(n > kLimit, kLimit, select(n < -kLimit, -kLimit, n));
  const T a = abs(x);
  return copy_sign(scale_by_power(mantissa75(a), exponent75(a) + T(k)), x);
}
GWM_INLINE float frexp_mantf(float x) { return frexp_mantissa(x); }
GWM_INLINE double frexp_mant(double x) { return frexp_mantissa(x); }
GWM_INLINE int32_t frexp_expf(float x) { return frexp_exponent(x); }
GWM_INLINE int32_t frexp_exp(double x) { return frexp_exponent(x); }
GWM_INLINE int32_t ilogbf(float x) { return integer_logb(x); }
GWM_INLINE int32_t ilogb(double x) { return integer_logb(x); }
GWM_INLINE float logbf(float x) { return float_logb(x); }
GWM_INLINE double logb(double x) { return float_logb(x); }
GWM_INLINE float ldexpf(float x, int32_t n) { return load_exponent(x, n); }
GWM_INLINE double ldexp(double x, int32_t n) { return load_exponent(x, n); }
GWM_INLINE float scalbnf(float x, int32_t n) { return load_exponent(x, n); }
GWM_INLINE double scalbn(double x, int32_t n) { return load_exponent(x, n); }

// ---- rounding ------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> GWM_INLINE T round_away(T x) {  // halves away from zero
  const T t = truncate(x);
  const T step = select(abs(x - t) >= T(0.5), T(1), T(0));
  return select(is_finite(x), copy_sign(abs(t) + step, x), x);
}
template <class T> GWM_INLINE int64_t to_int64_saturating(T x) {  // as PTX cvt.s64: clamps, INT64_MIN for NaN
  const bool in_range = (x >= T(-0x1p63)) & (x < T(0x1p63));
  const int64_t converted = int64_t(select(in_range, x, T(0)));
  return select(in_range, converted, select(x >= T(0x1p63), INT64_MAX, INT64_MIN));
}
GWM_INLINE float roundf(float x) { return round_away(x); }
GWM_INLINE double round(double x) { return round_away(x); }
GWM_INLINE int64_t llroundf(float x) { return to_int64_saturating(round_away(x)); }
GWM_INLINE int64_t llround(double x) { return to_int64_saturating(round_away(x)); }
GWM_INLINE float rintf(float x) { return round_even(x); }
GWM_INLINE double rint(double x) { return round_even(x); }
GWM_INLINE float nearbyintf(float x) { return round_even(x); }
GWM_INLINE double nearbyint(double x) { return round_even(x); }
GWM_INLINE float floorf(float x) { return __builtin_floorf(x); }
GWM_INLINE double floor(double x) { return __builtin_floor(x); }
GWM_INLINE float ceilf(float x) { return __builtin_ceilf(x); }
GWM_INLINE double ceil(double x) { return __builtin_ceil(x); }
GWM_INLINE float truncf(float x) { return truncate(x); }
GWM_INLINE double trunc(double x) { return truncate(x); }

// ---- signs, minimum, difference ----------------------------------------------------------------------------------------------------------------------

template <class T> GWM_INLINE T smaller(T a, T b) {  // a NaN operand loses, -0 < +0
  const T m = select(a < b, a, select(b < a, b, select(sign_bit(a), a, b)));
  return select(is_nan(a), b, select(is_nan(b), a, m));
}
template <class T> GWM_INLINE T next_after(T x, T y) {
  const Int<T> i = to_bits(x);
  const bool outward = (y > x) == (x > T(0));  // away from zero: the bit pattern grows
  const T stepped = from_bits(Int<T>(i + select(outward, Int<T>(1), Int<T>(-1))));
  const T from_zero = copy_sign(from_bits(Int<T>(1)), y);
  const T moved = select(x == T(0), from_zero, stepped);
  return select(is_nan(x) | is_nan(y), x + y, select(x == y, y, moved));
}
template <class T> GWM_INLINE T positive_difference(T a, T b) { return select(is_nan(a) | is_nan(b), a + b, select(a > b, a - b, T(0))); }
GWM_INLINE float fabsf(float x) { return abs(x); }
GWM_INLINE double fabs(double x) { return abs(x); }
GWM_INLINE float copysignf(float x, float y) { return copy_sign(x, y); }
GWM_INLINE double copysign(double x, double y) { return copy_sign(x, y); }
GWM_INLINE float fminf(float a, float b) { return smaller(a, b); }
GWM_INLINE double fmin(double a, double b) { return smaller(a, b); }
GWM_INLINE float fmaxf(float a, float b) { return -smaller(-a, -b); }
GWM_INLINE double fmax(double a, double b) { return -smaller(-a, -b); }
GWM_INLINE float fdimf(float a, float b) { return positive_difference(a, b); }
GWM_INLINE double fdim(double a, double b) { return positive_difference(a, b); }
GWM_INLINE float fmaf(float a, float b, float c) { return fma(a, b, c); }
GWM_INLINE float nextafterf(float x, float y) { return next_after(x, y); }
GWM_INLINE double nextafter(double x, double y) { return next_after(x, y); }

// ---- remainders ----------------------------------------------------------------------------------------------------------------------------------------------

// a - trunc(a / b) * b for a >= 0, b > 0, a / b < 2^53. The rounded quotient can reach the next integer but not pass it.
GWM_INLINE double remainder_step(double a, double b) {
  const double r = fma(-truncate(a / b), b, a);  // exact
  return select(r < 0.0, r + b, r);
}
// The same for the magnitudes of two floats, or small multiples of them, whose quotient can be as large as 2^277.
GWM_INLINE double remainder_large_quotient(double a, double b) {
  double r = a;
#pragma clang loop unroll(full)
  for (int k = 5; k >= 0; k--) r = remainder_step(r, b * from_bits(int64_t(1023 + 52 * k) << 52));
  return r;
}
GWM_SLOW_PATH2(double, remainder_large_quotient, double, double)
GWM_INLINE double positive_remainder(double a, double b) {
  const double r = or_remainder_large_quotient(!(a < b * 0x1p52), remainder_step(a, b), a, b);
  return select(a < b, a, r);  // also for b = inf
}
GWM_INLINE bool remainder_undefined(double x, double y) { return !(is_finite(x) & (abs(y) > 0.0)); }

GWM_INLINE float fmodf(float x, float y) {
  const double a = abs(double(x)), b = abs(double(y));
  const float r = copy_sign(float(positive_remainder(a, b)), x);
  return select(remainder_undefined(x, y), kNan<float>, r);
}
// IEEE remainder and the three low bits of the quotient (rounded to nearest, ties to even), of magnitudes.
struct NearestQuotient { double remainder; int32_t low_bits; };
GWM_INLINE NearestQuotient nearest_quotient(double a, double b) {
  double r = positive_remainder(a, 8.0 * b);
  int32_t q = 0;
  const bool four = r >= 4.0 * b;
  r = select(four, r - 4.0 * b, r); q += select(four, 4, 0);
  const bool two = r >= 2.0 * b;
  r = select(two, r - 2.0 * b, r); q += select(two, 2, 0);
  const bool one = r >= b;
  r = select(one, r - b, r); q += select(one, 1, 0);
  const bool up = (r + r > b) | ((r + r == b) & ((q & 1) != 0));
  return {select(up, r - b, r), q + select(up, 1, 0)};
}
GWM_INLINE float remainderf(float x, float y) {
  const double r = nearest_quotient(abs(double(x)), abs(double(y))).remainder;
  const float signed_r = float(flip_sign_if(sign_bit(x), r));
  return select(remainder_undefined(x, y), kNan<float>, signed_r);
}
GWM_INLINE int32_t remquo_quof(float x, float y) {
  const int32_t q = nearest_quotient(abs(double(x)), abs(double(y))).low_bits & 7;
  return select(remainder_undefined(x, y), 0, select(sign_bit(x) != sign_bit(y), -q, q));
}

// fp64: the quotient fits into 53 bits except in absurd cases, which go to the C library. Its fmod is exact, hence the same everywhere.
GWM_HOST_PATH2(double, libm_fmod, double, double)
GWM_HOST_PATH2(double, libm_remainder, double, double)
GWM_HOST_PATH2(int32_t, libm_remquo, double, double)

// Quotients from 2^52, and operands without a remainder. In all other cases the remainder is a multiple of the ulp of y and smaller than y: exact.
GWM_INLINE bool hard_quotient(double x, double y) { return !(abs(x) < abs(y) * 0x1p52); }
GWM_INLINE double fmod(double x, double y) {
  const double a = abs(x), b = abs(y);
  const double r = select(a < b, a, remainder_step(a, b));
  return or_libm_fmod(hard_quotient(x, y), copy_sign(r, x), x, y);
}
GWM_INLINE double remainder(double x, double y) {
  const double a = abs(x), b = abs(y);
  double r = select(a < 2.0 * b, a, remainder_step(a, 2.0 * b));
  const bool one = r >= b;
  r = select(one, r - b, r);
  const bool up = (r + r > b) | ((r + r == b) & one);
  r = select(up, r - b, r);
  // With denormals-are-zero, whether a copied subnormal r survives would be up to the compiler: the comparison makes it zero.
  return or_libm_remainder(hard_quotient(x, y), flip_sign_if(sign_bit(x), select(abs(r) > 0.0, r, 0.0)), x, y);
}
GWM_INLINE int32_t remquo_quo(double x, double y) {
  const double a = abs(x), b = abs(y);
  double r = select(a < 8.0 * b, a, remainder_step(a, 8.0 * b));
  const bool four = r >= 4.0 * b;
  r = select(four, r - 4.0 * b, r);
  const bool two = r >= 2.0 * b;
  r = select(two, r - 2.0 * b, r);
  const bool one = r >= b;
  r = select(one, r - b, r);
  const bool up = (r + r > b) | ((r + r == b) & one);
  const int32_t q = (select(four, 4, 0) + select(two, 2, 0) + select(one, 1, 0) + select(up, 1, 0)) & 7;
  return or_libm_remquo(hard_quotient(x, y), select(sign_bit(x) != sign_bit(y), -q, q), x, y);
}

}  // namespace gwm
