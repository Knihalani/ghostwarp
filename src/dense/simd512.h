// simd512.h - AVX-512 vectors behind the names that the kernel templates (*.inc) use. simd256.h and simd1.h define the same names for other tiers.
// Everything has internal linkage, because the including files are compiled for different instruction sets (src/base/cpu.h).
#pragma once
#include <immintrin.h>
#include <stdint.h>

namespace {
#define GW_INLINE inline __attribute__((always_inline))

struct VecF {
  using T = float;
  using Reg = __m512;
  using Mask = __mmask16;
  static constexpr int kWidth = 16, kRows = 14;   // kRows x 2 registers of a matrix block stay in registers
  static GW_INLINE Mask first(int64_t n) { return n >= 16 ? 0xffff : n <= 0 ? 0 : Mask((1u << n) - 1); }
  static GW_INLINE Reg zero() { return _mm512_setzero_ps(); }
  static GW_INLINE Reg set(T x) { return _mm512_set1_ps(x); }
  static GW_INLINE Reg load(const T* p) { return _mm512_loadu_ps(p); }
  static GW_INLINE Reg load(Mask m, const T* p) { return _mm512_maskz_loadu_ps(m, p); }   // other lanes are 0 and not read
  static GW_INLINE void store(T* p, Reg v) { _mm512_storeu_ps(p, v); }
  static GW_INLINE void store(Mask m, T* p, Reg v) { _mm512_mask_storeu_ps(p, m, v); }
  static GW_INLINE Reg add(Reg a, Reg b) { return _mm512_add_ps(a, b); }
  static GW_INLINE Reg mul(Reg a, Reg b) { return _mm512_mul_ps(a, b); }
  static GW_INLINE Reg fma(Reg a, Reg b, Reg c) { return _mm512_fmadd_ps(a, b, c); }
  static GW_INLINE void transpose(Reg* r) {         // r: kWidth registers
    Reg t[16];
    for (int i = 0; i < 16; i += 2) { t[i] = _mm512_unpacklo_ps(r[i], r[i + 1]); t[i + 1] = _mm512_unpackhi_ps(r[i], r[i + 1]); }
    for (int i = 0; i < 16; i += 4) {
      for (int j = 0; j < 2; j++) {
        const __m512d lo = _mm512_castps_pd(t[i + j]), hi = _mm512_castps_pd(t[i + 2 + j]);
        r[i + 2 * j] = _mm512_castpd_ps(_mm512_unpacklo_pd(lo, hi));
        r[i + 2 * j + 1] = _mm512_castpd_ps(_mm512_unpackhi_pd(lo, hi));
      }
    }
    for (int i = 0; i < 4; i++) {
      const Reg a = _mm512_shuffle_f32x4(r[i], r[i + 4], 0x88), b = _mm512_shuffle_f32x4(r[i], r[i + 4], 0xdd);
      const Reg c = _mm512_shuffle_f32x4(r[i + 8], r[i + 12], 0x88), d = _mm512_shuffle_f32x4(r[i + 8], r[i + 12], 0xdd);
      t[i] = _mm512_shuffle_f32x4(a, c, 0x88);
      t[i + 8] = _mm512_shuffle_f32x4(a, c, 0xdd);
      t[i + 4] = _mm512_shuffle_f32x4(b, d, 0x88);
      t[i + 12] = _mm512_shuffle_f32x4(b, d, 0xdd);
    }
    for (int i = 0; i < 16; i++) r[i] = t[i];
  }
};

struct VecD {
  using T = double;
  using Reg = __m512d;
  using Mask = __mmask8;
  static constexpr int kWidth = 8, kRows = 14;
  static GW_INLINE Mask first(int64_t n) { return n >= 8 ? 0xff : n <= 0 ? 0 : Mask((1u << n) - 1); }
  static GW_INLINE Reg zero() { return _mm512_setzero_pd(); }
  static GW_INLINE Reg set(T x) { return _mm512_set1_pd(x); }
  static GW_INLINE Reg load(const T* p) { return _mm512_loadu_pd(p); }
  static GW_INLINE Reg load(Mask m, const T* p) { return _mm512_maskz_loadu_pd(m, p); }
  static GW_INLINE void store(T* p, Reg v) { _mm512_storeu_pd(p, v); }
  static GW_INLINE void store(Mask m, T* p, Reg v) { _mm512_mask_storeu_pd(p, m, v); }
  static GW_INLINE Reg add(Reg a, Reg b) { return _mm512_add_pd(a, b); }
  static GW_INLINE Reg mul(Reg a, Reg b) { return _mm512_mul_pd(a, b); }
  static GW_INLINE Reg fma(Reg a, Reg b, Reg c) { return _mm512_fmadd_pd(a, b, c); }
  static GW_INLINE void transpose(Reg* r) {
    Reg t[8];
    for (int i = 0; i < 8; i += 2) { t[i] = _mm512_unpacklo_pd(r[i], r[i + 1]); t[i + 1] = _mm512_unpackhi_pd(r[i], r[i + 1]); }
    for (int i = 0; i < 2; i++) {
      const Reg a = _mm512_shuffle_f64x2(t[i], t[i + 2], 0x88), b = _mm512_shuffle_f64x2(t[i], t[i + 2], 0xdd);
      const Reg c = _mm512_shuffle_f64x2(t[i + 4], t[i + 6], 0x88), d = _mm512_shuffle_f64x2(t[i + 4], t[i + 6], 0xdd);
      r[i] = _mm512_shuffle_f64x2(a, c, 0x88);
      r[i + 4] = _mm512_shuffle_f64x2(a, c, 0xdd);
      r[i + 2] = _mm512_shuffle_f64x2(b, d, 0x88);
      r[i + 6] = _mm512_shuffle_f64x2(b, d, 0xdd);
    }
  }
};
}  // namespace
