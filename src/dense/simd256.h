// simd256.h - AVX2 vectors behind the names of simd512.h.
#pragma once
#include <immintrin.h>
#include <stdint.h>

namespace {
#define GW_INLINE inline __attribute__((always_inline))

alignas(64) constexpr int32_t kFirstLanes[16] = {-1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0};

struct VecF {
  using T = float;
  using Reg = __m256;
  using Mask = __m256i;
  static constexpr int kWidth = 8, kRows = 6;
  static GW_INLINE Mask first(int64_t n) { n = n > 8 ? 8 : n < 0 ? 0 : n; return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(kFirstLanes + 8 - n)); }
  static GW_INLINE Reg zero() { return _mm256_setzero_ps(); }
  static GW_INLINE Reg set(T x) { return _mm256_set1_ps(x); }
  static GW_INLINE Reg load(const T* p) { return _mm256_loadu_ps(p); }
  static GW_INLINE Reg load(Mask m, const T* p) { return _mm256_maskload_ps(p, m); }
  static GW_INLINE void store(T* p, Reg v) { _mm256_storeu_ps(p, v); }
  static GW_INLINE void store(Mask m, T* p, Reg v) { _mm256_maskstore_ps(p, m, v); }
  static GW_INLINE Reg add(Reg a, Reg b) { return _mm256_add_ps(a, b); }
  static GW_INLINE Reg mul(Reg a, Reg b) { return _mm256_mul_ps(a, b); }
  static GW_INLINE Reg fma(Reg a, Reg b, Reg c) { return _mm256_fmadd_ps(a, b, c); }
  static GW_INLINE void transpose(Reg* r) {
    Reg t[8], u[8];
    for (int i = 0; i < 8; i += 2) { t[i] = _mm256_unpacklo_ps(r[i], r[i + 1]); t[i + 1] = _mm256_unpackhi_ps(r[i], r[i + 1]); }
    for (int i = 0; i < 8; i += 4) {
      u[i] = _mm256_shuffle_ps(t[i], t[i + 2], 0x44);
      u[i + 1] = _mm256_shuffle_ps(t[i], t[i + 2], 0xee);
      u[i + 2] = _mm256_shuffle_ps(t[i + 1], t[i + 3], 0x44);
      u[i + 3] = _mm256_shuffle_ps(t[i + 1], t[i + 3], 0xee);
    }
    for (int i = 0; i < 4; i++) { r[i] = _mm256_permute2f128_ps(u[i], u[i + 4], 0x20); r[i + 4] = _mm256_permute2f128_ps(u[i], u[i + 4], 0x31); }
  }
};

struct VecD {
  using T = double;
  using Reg = __m256d;
  using Mask = __m256i;
  static constexpr int kWidth = 4, kRows = 6;
  static GW_INLINE Mask first(int64_t n) { n = n > 4 ? 4 : n < 0 ? 0 : n; return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(kFirstLanes + 8 - 2 * n)); }
  static GW_INLINE Reg zero() { return _mm256_setzero_pd(); }
  static GW_INLINE Reg set(T x) { return _mm256_set1_pd(x); }
  static GW_INLINE Reg load(const T* p) { return _mm256_loadu_pd(p); }
  static GW_INLINE Reg load(Mask m, const T* p) { return _mm256_maskload_pd(p, m); }
  static GW_INLINE void store(T* p, Reg v) { _mm256_storeu_pd(p, v); }
  static GW_INLINE void store(Mask m, T* p, Reg v) { _mm256_maskstore_pd(p, m, v); }
  static GW_INLINE Reg add(Reg a, Reg b) { return _mm256_add_pd(a, b); }
  static GW_INLINE Reg mul(Reg a, Reg b) { return _mm256_mul_pd(a, b); }
  static GW_INLINE Reg fma(Reg a, Reg b, Reg c) { return _mm256_fmadd_pd(a, b, c); }
  static GW_INLINE void transpose(Reg* r) {
    const Reg a = _mm256_unpacklo_pd(r[0], r[1]), b = _mm256_unpackhi_pd(r[0], r[1]), c = _mm256_unpacklo_pd(r[2], r[3]), d = _mm256_unpackhi_pd(r[2], r[3]);
    r[0] = _mm256_permute2f128_pd(a, c, 0x20);
    r[1] = _mm256_permute2f128_pd(b, d, 0x20);
    r[2] = _mm256_permute2f128_pd(a, c, 0x31);
    r[3] = _mm256_permute2f128_pd(b, d, 0x31);
  }
};
}  // namespace
