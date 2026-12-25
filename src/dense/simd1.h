// simd1.h - "vectors" of one element behind the names of simd512.h: the generic tier, and the plainest reading of every kernel template.
#pragma once
#include <stdint.h>

namespace {
#define GW_INLINE inline __attribute__((always_inline))

template <class Scalar> struct VecOne {
  using T = Scalar;
  using Reg = Scalar;
  using Mask = bool;
  static constexpr int kWidth = 1, kRows = 4;
  static GW_INLINE Mask first(int64_t n) { return n > 0; }
  static GW_INLINE Reg zero() { return 0; }
  static GW_INLINE Reg set(T x) { return x; }
  static GW_INLINE Reg load(const T* p) { return *p; }
  static GW_INLINE Reg load(Mask m, const T* p) { return m ? *p : 0; }
  static GW_INLINE void store(T* p, Reg v) { *p = v; }
  static GW_INLINE void store(Mask m, T* p, Reg v) { if (m) *p = v; }
  static GW_INLINE Reg add(Reg a, Reg b) { return a + b; }
  static GW_INLINE Reg mul(Reg a, Reg b) { return a * b; }
  static GW_INLINE Reg fma(Reg a, Reg b, Reg c) { return sizeof(T) == 4 ? T(__builtin_fmaf(float(a), float(b), float(c))) : T(__builtin_fma(a, b, c)); }
  static GW_INLINE void transpose(Reg*) {}
};
using VecF = VecOne<float>;
using VecD = VecOne<double>;
}  // namespace
