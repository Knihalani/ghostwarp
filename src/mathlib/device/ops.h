// ops.h - the vocabulary in which the device math functions are written.
//
// The functions in this directory are ordinary scalar C++: `float expf(float x)`. They are compiled twice.
//   - Natively, into the engine: mathlib::eval() and the interpreter call them.
//   - To LLVM bitcode with GW_MATH_BITCODE (library.cpp). link() widens that scalar IR, instruction by instruction, to any number of lanes.
// Both are the same sequence of IEEE operations, so both give the same bits on every ISA and lane count.
//
// Rules for a function body
//   - Straight-line code: no loops, no `if`, no `&&` / `||` on conditions that cost something. Use select(), `&`, `|`. The widener rejects branches, and
//     a unit test compiles every function.
//   - Rare cases go into a slow path (GWM_SLOW_PATH below). Vector code tests once whether any lane needs it.
//   - Operations that AVX-512 has as one instruction and other ISAs do not are the gwop_* functions below. The generic version defines their result.
//   - No operation whose result depends on the ISA (vrcp14ps ...) outside approx_*.h.
#pragma once
#include <stdint.h>

#ifndef GWM_INLINE
#define GWM_INLINE static inline __attribute__((always_inline))
#endif

// `|` and `&` on conditions are deliberate, see above.
#pragma clang diagnostic ignored "-Wbitwise-instead-of-logical"

namespace gwm {

template <class T> struct Format;
template <> struct Format<float> {
  using Int = int32_t;
  using UInt = uint32_t;
  static constexpr int kMantissaBits = 23, kBias = 127, kDigits = 24;
  static constexpr float kMinNormal = 0x1p-126f, kMax = 0x1.fffffep127f;
};
template <> struct Format<double> {
  using Int = int64_t;
  using UInt = uint64_t;
  static constexpr int kMantissaBits = 52, kBias = 1023, kDigits = 53;
  static constexpr double kMinNormal = 0x1p-1022, kMax = 0x1.fffffffffffffp1023;
};
template <class T> using Int = typename Format<T>::Int;
template <class T> using UInt = typename Format<T>::UInt;

template <class T> inline constexpr T kInf = T(__builtin_inf());
template <class T> inline constexpr T kNan = T(__builtin_nan(""));

GWM_INLINE int32_t to_bits(float x) { return __builtin_bit_cast(int32_t, x); }
GWM_INLINE int64_t to_bits(double x) { return __builtin_bit_cast(int64_t, x); }
GWM_INLINE float from_bits(int32_t i) { return __builtin_bit_cast(float, i); }
GWM_INLINE double from_bits(int64_t i) { return __builtin_bit_cast(double, i); }

GWM_INLINE float fma(float a, float b, float c) { return __builtin_fmaf(a, b, c); }
GWM_INLINE double fma(double a, double b, double c) { return __builtin_fma(a, b, c); }
GWM_INLINE float abs(float x) { return __builtin_fabsf(x); }
GWM_INLINE double abs(double x) { return __builtin_fabs(x); }
GWM_INLINE float sqrt(float x) { return __builtin_sqrtf(x); }
GWM_INLINE double sqrt(double x) { return __builtin_sqrt(x); }
GWM_INLINE float round_even(float x) { return __builtin_rintf(x); }
GWM_INLINE double round_even(double x) { return __builtin_rint(x); }
GWM_INLINE float truncate(float x) { return __builtin_truncf(x); }
GWM_INLINE double truncate(double x) { return __builtin_trunc(x); }
GWM_INLINE float copy_sign(float magnitude, float sign) { return __builtin_copysignf(magnitude, sign); }
GWM_INLINE double copy_sign(double magnitude, double sign) { return __builtin_copysign(magnitude, sign); }

template <class T> GWM_INLINE T select(bool c, T if_true, T if_false) { return c ? if_true : if_false; }
// minps / maxps semantics: the second operand if one of them is NaN.
template <class T> GWM_INLINE T min_or_second(T a, T b) { return a < b ? a : b; }
template <class T> GWM_INLINE T max_or_second(T a, T b) { return a > b ? a : b; }

template <class T> GWM_INLINE bool is_nan(T x) { return x != x; }
template <class T> GWM_INLINE bool is_finite(T x) { return abs(x) < kInf<T>; }  // false for NaN
template <class T> GWM_INLINE bool sign_bit(T x) { return to_bits(x) < 0; }
template <class T> GWM_INLINE T flip_sign_if(bool c, T x) { return select(c, -x, x); }
// x with its sign flipped if the lowest bit of n is set.
GWM_INLINE float flip_sign_by_parity(float x, int32_t n) { return from_bits(int32_t(uint32_t(to_bits(x)) ^ (uint32_t(n) << 31))); }
GWM_INLINE double flip_sign_by_parity(double x, int64_t n) { return from_bits(int64_t(uint64_t(to_bits(x)) ^ (uint64_t(n) << 63))); }

// c[0] + x * (c[1] + x * (c[2] + ...)), one FMA per degree.
template <class T, int N> GWM_INLINE T horner(T x, const T (&c)[N]) {
  T p = c[N - 1];
#pragma clang loop unroll(full)
  for (int i = N - 2; i >= 0; i--) p = fma(p, x, c[i]);
  return p;
}

// ---- operations with an AVX-512 instruction -------------------------------------------------------------------------------------------------------------

namespace generic {

// a * 2^n with one rounding, for a = 0, 2^-2 <= |a| < 2^2, inf or NaN. n is integral or +-inf.
template <class T> GWM_INLINE T scale_by_power(T a, T n) {
  constexpr T kLimit = 2 * Format<T>::kBias - 2;  // beyond it the result is 0 or inf anyway; within it both factors are normal numbers
  n = max_or_second(n, -kLimit);
  n = min_or_second(n, kLimit);
  const Int<T> k = Int<T>(n), half = k >> 1, rest = k - half;
  const T f1 = from_bits(Int<T>((half + Format<T>::kBias) << Format<T>::kMantissaBits));
  const T f2 = from_bits(Int<T>((rest + Format<T>::kBias) << Format<T>::kMantissaBits));
  return a * f1 * f2;  // the first product is exact whenever the result is not 0
}

// |x| = m * 2^e with m in [0.75, 1.5) and integral e.
template <class T> struct Split { T m, e; };
template <class T> GWM_INLINE Split<T> split75(T x) {
  constexpr int kShift = Format<T>::kMantissaBits;
  constexpr Int<T> kThreeQuarters = (Int<T>(Format<T>::kBias - 1) << kShift) | (Int<T>(1) << (kShift - 1));
  constexpr int kLift = kShift + 2;  // brings subnormal numbers into the normal range
  const T a = abs(x);
  const bool tiny = a < Format<T>::kMinNormal;
  const T normal = select(tiny, a * T(Int<T>(1) << kLift), a);
  const Int<T> i = to_bits(normal) - kThreeQuarters;
  const T e = T(i >> kShift);
  return {from_bits(Int<T>((i & ((Int<T>(1) << kShift) - 1)) + kThreeQuarters)), select(tiny, e - T(kLift), e)};
}
// e above for x >= 0. -inf for 0, inf for inf, NaN for x < 0 and NaN.
template <class T> GWM_INLINE T exponent75(T x) {
  const T finite = select(x == T(0), -kInf<T>, split75(x).e);
  return select(x >= T(0), select(x < kInf<T>, finite, x), kNan<T>);
}
// m above for x >= 0. 1 for +0 and inf, finite for -0, NaN for x < 0 and NaN.
template <class T> GWM_INLINE T mantissa75(T x) {
  const T ordinary = select((x == T(0)) | (x == kInf<T>), T(1), split75(x).m);
  return select(x >= T(0), ordinary, kNan<T>);
}
// x - round_even(x); 0 for +-inf.
template <class T> GWM_INLINE T centred_fraction(T x) { return select(abs(x) == kInf<T>, T(0), x - round_even(x)); }
// True for zero, subnormal, infinite and NaN x.
template <class T> GWM_INLINE bool is_unusual(T x) {
  constexpr int kShift = Format<T>::kMantissaBits;
  const UInt<T> magnitude = UInt<T>(to_bits(x)) & ~(UInt<T>(1) << (8 * sizeof(T) - 1));
  return magnitude - (UInt<T>(1) << kShift) >= (UInt<T>(2 * Format<T>::kBias) << kShift);
}

}  // namespace generic

// name(args), implemented by the generic version above and by one AVX-512 instruction or two.
#define GWM_FOR_EACH_OP(X2, X1, X1B) \
  X2(scale_by_power, f32, float) X2(scale_by_power, f64, double) \
  X1(exponent75, f32, float) X1(exponent75, f64, double) \
  X1(mantissa75, f32, float) X1(mantissa75, f64, double) \
  X1(centred_fraction, f32, float) X1(centred_fraction, f64, double) \
  X1B(is_unusual, f32, float) X1B(is_unusual, f64, double)

#ifdef GW_MATH_BITCODE
extern "C" {
#define GWM_OP2(name, ty, T) __attribute__((const, nothrow)) T gwop_##name##_##ty(T, T);
#define GWM_OP1(name, ty, T) __attribute__((const, nothrow)) T gwop_##name##_##ty(T);
#define GWM_OP1B(name, ty, T) __attribute__((const, nothrow)) bool gwop_##name##_##ty(T);
GWM_FOR_EACH_OP(GWM_OP2, GWM_OP1, GWM_OP1B)
#undef GWM_OP2
#undef GWM_OP1
#undef GWM_OP1B
// Element i & (size - 1) of a table with `size` (a power of two) entries.
__attribute__((pure, nothrow)) float gwop_table_f32(const float* table, int32_t i, int32_t size);
__attribute__((pure, nothrow)) double gwop_table_f64(const double* table, int64_t i, int32_t size);
}
#define GWM_OP2(name, ty, T) GWM_INLINE T name(T a, T b) { return gwop_##name##_##ty(a, b); }
#define GWM_OP1(name, ty, T) GWM_INLINE T name(T a) { return gwop_##name##_##ty(a); }
#define GWM_OP1B(name, ty, T) GWM_INLINE bool name(T a) { return gwop_##name##_##ty(a); }
template <int N> GWM_INLINE float table(const float (&t)[N], int32_t i) { return gwop_table_f32(t, i, N); }
template <int N> GWM_INLINE double table(const double (&t)[N], int64_t i) { return gwop_table_f64(t, i, N); }
#else
#define GWM_OP2(name, ty, T) GWM_INLINE T name(T a, T b) { return generic::name(a, b); }
#define GWM_OP1(name, ty, T) GWM_INLINE T name(T a) { return generic::name(a); }
#define GWM_OP1B(name, ty, T) GWM_INLINE bool name(T a) { return generic::name(a); }
template <int N> GWM_INLINE float table(const float (&t)[N], int32_t i) { return t[i & (N - 1)]; }
template <int N> GWM_INLINE double table(const double (&t)[N], int64_t i) { return t[i & (N - 1)]; }
#endif
GWM_FOR_EACH_OP(GWM_OP2, GWM_OP1, GWM_OP1B)
#undef GWM_OP2
#undef GWM_OP1
#undef GWM_OP1B

// ---- slow paths ---------------------------------------------------------------------------------------------------------------------------------------------
//
// GWM_SLOW_PATH1(float, sin_large, float) after the definition of sin_large(float) defines
//     float or_sin_large(bool rare, float fast, float x)          = rare ? sin_large(x) : fast
// In vector code this is one test and a jump over a block that runs only if some active lane is rare. The slow function is itself a function in the sense of this
// file, and is widened as well.
// GWM_HOST_PATH1 is the same for a function of host_paths.cpp, which cannot be widened: it is called for one lane after the other.
#ifdef GW_MATH_BITCODE
#define GWM_GUARDED_CALL1(kind, T, name, A) \
  extern "C" __attribute__((const, nothrow)) T kind##_##name(A, bool); \
  GWM_INLINE T or_##name(bool rare, T fast, A a) { const T slow = kind##_##name(a, rare); return rare ? slow : fast; }
#define GWM_GUARDED_CALL2(kind, T, name, A, B) \
  extern "C" __attribute__((const, nothrow)) T kind##_##name(A, B, bool); \
  GWM_INLINE T or_##name(bool rare, T fast, A a, B b) { const T slow = kind##_##name(a, b, rare); return rare ? slow : fast; }
#define GWM_SLOW_PATH1(T, name, A) \
  extern "C" T gwslow_##name(A a) { return name(a); } \
  GWM_GUARDED_CALL1(gwguard, T, name, A)
#define GWM_SLOW_PATH2(T, name, A, B) \
  extern "C" T gwslow_##name(A a, B b) { return name(a, b); } \
  GWM_GUARDED_CALL2(gwguard, T, name, A, B)
#define GWM_HOST_PATH1(T, name, A) GWM_GUARDED_CALL1(gwhost, T, name, A)
#define GWM_HOST_PATH2(T, name, A, B) GWM_GUARDED_CALL2(gwhost, T, name, A, B)
#else
#define GWM_SLOW_PATH1(T, name, A) GWM_INLINE T or_##name(bool rare, T fast, A a) { return __builtin_expect(rare, 0) ? name(a) : fast; }
#define GWM_SLOW_PATH2(T, name, A, B) GWM_INLINE T or_##name(bool rare, T fast, A a, B b) { return __builtin_expect(rare, 0) ? name(a, b) : fast; }
#define GWM_HOST_PATH1(T, name, A) T name(A); GWM_SLOW_PATH1(T, name, A)
#define GWM_HOST_PATH2(T, name, A, B) T name(A, B); GWM_SLOW_PATH2(T, name, A, B)
#endif

}  // namespace gwm
