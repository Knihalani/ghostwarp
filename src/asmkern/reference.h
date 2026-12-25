// reference.h - what every generated kernel computes, written as plainly as possible. The tests and the tuner compare the assembly with these bit for bit.
// Header with internal linkage only: it is compiled into tests and tools, never into the library.
#pragma once
#include <initializer_list>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "kernel_abi.h"

namespace gw::asmkern::ref {
namespace {

inline float fma1(float a, float b, float c) { return __builtin_fmaf(a, b, c); }
inline double fma1(double a, double b, double c) { return __builtin_fma(a, b, c); }

template <class T> void gemm(long kc, const T* a, const T* b, T* c, long ldc_bytes) {
  constexpr int NR = 128 / sizeof(T);
  for (long k = 0; k < kc; k++) for (int i = 0; i < 14; i++) { T* r = (T*)((char*)c + i * ldc_bytes); for (int j = 0; j < NR; j++) r[j] = fma1(a[k * 14 + i], b[k * NR + j], r[j]); }
}

// kind 0: W+E+N+S (Jacobi with the factor 1/4 kept in the lane scale), 1: fma(c0, fma(c1, C, W+E+N+S), C), 2: c2 * (W+E+N+S)
inline float star_op(int kind, const float* q, float w, float c, float e, float n, float s) {
  const float t = ((w + e) + n) + s;
  return kind == 0 ? t : kind == 1 ? fma1(q[0], fma1(q[1], c, t), c) : q[2] * t;
}
inline void star(int kind, const gwa_star_row* p, int64_t n) {
  const int32_t* idx = (const int32_t*)p->idx;
  for (int64_t i = 0; i < n; i++) {
    float a[16], b[16], r[16];
    const float *w1 = p->w1 + 16 * i, *u1 = p->u1 + 16 * i;
    for (int l = 0; l < 16; l++) a[l] = star_op(kind, p->coef, w1[l - 16], w1[l], w1[l + 16], p->w0[16 * i + l], p->w2[16 * i + l]);
    memcpy(p->u2 + 16 * i, a, 64);
    for (int l = 0; l < 16; l++) b[l] = star_op(kind, p->coef, u1[l - 32], u1[l - 16], u1[l], p->u0[16 * i - 16 + l], p->u2[16 * i - 16 + l]);
    p->out[i] = b[0];
    for (int l = 0; l < 16; l++) r[l] = idx[l] & 16 ? p->in[i] : b[idx[l] & 15];
    memcpy(p->wn + 16 * i, r, 64);
  }
}

// Conway's rule on bit planes. A row is 64 cells per word; l and r are the words left and right of c.
inline uint64_t life_word(const uint64_t l[3], const uint64_t c[3], const uint64_t r[3]) {
  uint64_t out = 0;
  for (int x = 0; x < 64; x++) {
    auto bit = [&](int row, int d) -> int { const int q = x + d; return q < 0 ? l[row] >> 63 & 1 : q > 63 ? r[row] & 1 : c[row] >> q & 1; };
    int n = 0; for (int row = 0; row < 3; row++) for (int d = -1; d <= 1; d++) n += bit(row, d);
    const int own = bit(1, 0); n -= own;
    if (n == 3 || (own && n == 2)) out |= 1ull << x;
  }
  return out;
}
inline void life_b3s23(const gwa_life_col* p, int64_t rows) {
  const int64_t* idx = (const int64_t*)p->idx;
  for (int64_t v = 0; v < rows; v += 2) {
    uint64_t t[2][8];
    for (int q = 0; q < 2; q++) for (int k = 0; k < 8; k++) { uint64_t l[3], c[3], r[3]; for (int d = 0; d < 3; d++) { const int64_t y = (v + q + d - 1) * 8 + k; l[d] = p->w0[y]; c[d] = p->w1[y]; r[d] = p->w2[y]; } t[q][k] = life_word(l, c, r); }
    for (int q = 0; q < 2; q++) memcpy(p->u2 + (v + q) * 8, t[q], 64);
    for (int q = 0; q < 2; q++) for (int k = 0; k < 8; k++) { uint64_t l[3], c[3], r[3]; for (int d = 0; d < 3; d++) { const int64_t y = (v + q + d - 2) * 8 + k; l[d] = p->u0[y]; c[d] = p->u1[y]; r[d] = p->u2[y]; } t[q][k] = life_word(l, c, r); }
    for (int q = 0; q < 2; q++) { p->out[(v + q) * p->out_pitch] = t[q][0]; uint64_t w[8]; for (int k = 0; k < 8; k++) w[k] = idx[k] & 8 ? p->in[(v + q) * p->in_pitch] : t[q][idx[k] & 7]; memcpy(p->wn + (v + q) * 8, w, 64); }
  }
}

inline uint32_t digit(uint32_t key, uint64_t mask) { uint32_t d = 0; int n = 0; for (int b = 0; b < 32; b++) if (mask >> b & 1) d |= (key >> b & 1) << n++; return d; }
inline void scatter_pack(const uint32_t* k, const uint32_t* v, int64_t n, uint64_t mask, uint32_t* o, uint64_t* dst) { for (int64_t i = 0; i < n; i++) dst[o[digit(k[i], mask)]++] = k[i] | uint64_t(v[i]) << 32; }
inline void scatter_kv(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint64_t* dst) { for (int64_t i = 0; i < n; i++) dst[o[digit(uint32_t(kv[i]), mask)]++] = kv[i]; }
inline void scatter_unpack(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk, uint32_t* dv) { for (int64_t i = 0; i < n; i++) { const uint32_t p = o[digit(uint32_t(kv[i]), mask)]++; dk[p] = uint32_t(kv[i]); dv[p] = uint32_t(kv[i] >> 32); } }
inline void scatter_keys(const uint32_t* k, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk) { for (int64_t i = 0; i < n; i++) dk[o[digit(k[i], mask)]++] = k[i]; }

template <class T, int N> void smm(const T* a, const T* b, T* c, int64_t count) {
  for (int64_t q = 0; q < count; q++, a += N * N, b += N * N, c += N * N)
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) { T s = 0; for (int k = 0; k < N; k++) s = fma1(a[i * N + k], b[k * N + j], s); c[i * N + j] = s; }
}

// ---- FP32 GEMM in int8 digits: readout of the block before, then the exact sums of this one
inline void i8x6(const gwa_i8x6_call& c) {
  if (c.out) for (int r = 0; r < 32; r++) for (int j = 0; j < 16; j++) {
    const auto w = [&](int k) { return double(c.tiles[k * 512 + r * 16 + j]); };
    const double t = ((w(0) * 65536 + w(1) * 256 + w(2)) * c.col_scale[j]) * c.row_scale[r];
    c.out[r * 16 + j] = c.first ? t : c.out[r * 16 + j] + t;
  }
  if (!c.a) return;
  for (int i = 0; i < 6 * 256; i++) c.tiles[i] = 0;
  for (int k = 0; k < 256; k++) for (int p = 0; p < 3; p++) for (int q = 0; p + q < 3; q++) for (int r = 0; r < 32; r++) for (int j = 0; j < 16; j++)
    c.tiles[(p + q) * 512 + r * 16 + j] += c.a[k / 64 * 6144 + p * 2048 + r * 64 + k % 64] * c.b[k / 64 * 3072 + q * 1024 + k % 64 / 4 * 64 + j * 4 + k % 4];
}

// ---- elementary functions, one element at a time (the scalar form of src/mathlib: expf, logf, sinf)
inline float exp1(float x) {
  x = 100.f < x ? 100.f : x;                           // NaN passes both comparisons unchanged
  x = -105.f > x ? -105.f : x;
  const float n = nearbyintf(x * 0x1.715476p+0f);
  float r = fma1(n, -0x1.62e43p-1f, x);
  r = fma1(n, 0x1.05c61p-29f, r);
  float p = 0x1.6ab6ccp-10f;
  for (float c : {0x1.123de4p-7f, 0x1.555864p-5f, 0x1.55548cp-3f, 0x1.fffffcp-2f, 1.f, 1.f}) p = fma1(p, r, c);
  return n == n ? (float)ldexp((double)p, (int)n) : n;   // one rounding, also for subnormal results
}
inline float log1(float x) {
  if (x != x || x < 0) return NAN;
  float m = 1, e = 0;
  if (x == 0 || x == INFINITY) e = x == 0 ? -INFINITY : INFINITY;
  else { int q; m = frexpf(x, &q); if (m < 0.75f) m *= 2, q--; e = (float)q; }   // m in [0.75, 1.5)
  const float r = m - 1;
  float p = -0x1.71e13ap-5f;
  for (float c : {0x1.acf0ecp-4f, -0x1.0d97fep-3f, 0x1.28805p-3f, -0x1.54efdep-3f, 0x1.996ab2p-3f, -0x1.00004ep-2f, 0x1.5555a8p-2f, -0x1p-1f}) p = fma1(p, r, c);
  return fma1(e, 0x1.62e43p-1f, fma1(p, r * r, r));
}
inline float sin1(float x) {                           // |x| <= 2^17
  const float t = fma1(x, 0x1.45f306p-2f, 0x1.8p23f), q = t - 0x1.8p23f;
  float r = fma1(q, -0x1.921fb4p+1f, x);
  r = fma1(q, -0x1.4442dp-23f, r);
  r = fma1(q, -0x1.846988p-47f, r);
  const float s = r * r;
  float p = 0x1.5dc992p-19f;
  for (float c : {-0x1.9f70eap-13f, 0x1.110ed6p-7f, -0x1.55554cp-3f, 0.f}) p = fma1(p, s, c);
  p = fma1(p, r, r);
  uint32_t a, b;
  memcpy(&a, &t, 4);
  memcpy(&b, &p, 4);
  b ^= a << 31;
  memcpy(&p, &b, 4);
  return p;
}

}  // namespace
}  // namespace gw::asmkern::ref
