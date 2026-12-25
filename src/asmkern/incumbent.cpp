// incumbent.cpp - the same algorithms written with intrinsics and scheduled by the compiler. They are what the assembly has to beat, and what runs wherever it
// does not. GEMM, stencil, automaton and scatter come from the prototypes behind the engine modules (dense/exact.h, tv2d.h row_ab, tvlife.h col_ab, radix.hpp).
#include <immintrin.h>
#include "kernel_abi.h"

#define AI inline __attribute__((always_inline))
#ifdef GWA_EXPORT
#define GWA_C extern "C" __attribute__((noinline))
#else
#define GWA_C extern "C" __attribute__((noinline, visibility("hidden")))
#endif
namespace {
typedef __m512 V;
typedef __m512i I;

template <class T> struct Z;
template <> struct Z<float> { using V = __m512; static constexpr int W = 16; static AI V l(const float* p) { return _mm512_loadu_ps(p); } static AI void s(float* p, V v) { _mm512_storeu_ps(p, v); } static AI V b(float x) { return _mm512_set1_ps(x); } static AI V fma(V a, V b, V c) { return _mm512_fmadd_ps(a, b, c); } };
template <> struct Z<double> { using V = __m512d; static constexpr int W = 8; static AI V l(const double* p) { return _mm512_loadu_pd(p); } static AI void s(double* p, V v) { _mm512_storeu_pd(p, v); } static AI V b(double x) { return _mm512_set1_pd(x); } static AI V fma(V a, V b, V c) { return _mm512_fmadd_pd(a, b, c); } };

template <class T> AI void gemm(int64_t kc, const T* a, const T* b, T* c, int64_t ldc, const char* next) {
  using Q = Z<T>; constexpr int W = Q::W, MR = 14; typename Q::V r[MR][2]; const auto row = [&](int i) { return (T*)((char*)c + i * ldc); };
#pragma clang loop unroll(full)
  for (int i = 0; i < MR; i++) { r[i][0] = Q::l(row(i)); r[i][1] = Q::l(row(i) + W); }
  for (int64_t k = 0; k < kc; k++, a += MR, b += 2 * W) {
    const auto y0 = Q::l(b), y1 = Q::l(b + W);
    _mm_prefetch((const char*)(b + 2 * W) + 768, _MM_HINT_T0); _mm_prefetch((const char*)(b + 2 * W) + 832, _MM_HINT_T0);
    if (next && !(k & 3)) { _mm_prefetch(next, _MM_HINT_T1); next += 64; }
#pragma clang loop unroll(full)
    for (int i = 0; i < MR; i++) { const auto x = Q::b(a[i]); r[i][0] = Q::fma(x, y0, r[i][0]); r[i][1] = Q::fma(x, y1, r[i][1]); }
  }
#pragma clang loop unroll(full)
  for (int i = 0; i < MR; i++) { Q::s(row(i), r[i][0]); Q::s(row(i) + W, r[i][1]); }
}

AI V ld(const float* p) { return _mm512_load_ps(p); }
template <int KIND> AI V star_op(V q0, V q1, V w, V c, V e, V n, V s) {
  const V t = _mm512_add_ps(_mm512_add_ps(_mm512_add_ps(w, e), n), s);
  return KIND == 0 ? t : _mm512_fmadd_ps(q0, _mm512_fmadd_ps(q1, c, t), c);
}
template <int KIND> AI void star(const gwa_star_row* p, int64_t n) {
  const float *__restrict w0 = p->w0, *__restrict w1 = p->w1, *__restrict w2 = p->w2, *__restrict u0 = p->u0, *__restrict u1 = p->u1, *__restrict in = p->in;
  float *__restrict u2 = p->u2, *__restrict wn = p->wn, *__restrict out = p->out; const I idx = _mm512_loadu_si512(p->idx);
  const V q0 = KIND ? _mm512_set1_ps(p->coef[0]) : _mm512_setzero_ps(), q1 = KIND ? _mm512_set1_ps(p->coef[1]) : q0;
  V aw = ld(w1 - 16), ac = ld(w1), bw = ld(u1 - 32), bc = ld(u1 - 16), pa = ld(u2 - 16);
  for (int64_t i = 0; i < n; i++) {
    V ae = ld(w1 + 16 * i + 16), a = star_op<KIND>(q0, q1, aw, ac, ae, ld(w0 + 16 * i), ld(w2 + 16 * i));
    aw = ac; ac = ae; _mm512_store_ps(u2 + 16 * i, a);
    V be = ld(u1 + 16 * i), b = star_op<KIND>(q0, q1, bw, bc, be, ld(u0 + 16 * i - 16), pa);
    bw = bc; bc = be; pa = a;
    _mm_store_ss(out + i, _mm512_castps512_ps128(b)); b = _mm512_permutex2var_ps(b, idx, _mm512_zextps128_ps512(_mm_load_ss(in + i)));
    _mm512_store_ps(wn + 16 * i, b);
  }
}

#define T3(a, b, c, imm) _mm512_ternarylogic_epi64(a, b, c, imm)
AI I li(const uint64_t* p) { return _mm512_load_si512(p); }
AI void sum3(I l, I c, I r, I& s0, I& s1) { I a = _mm512_shldi_epi64(c, l, 1), b = _mm512_shrdi_epi64(c, r, 1); s0 = T3(a, c, b, 0x96); s1 = T3(a, c, b, 0xe8); }
AI I half(I a0, I a1, I d0, I d1, I d2, I x) { I g0 = T3(d2, d1, a1, 0x86), g1 = T3(x, d1, a1, 0x6f), g2 = T3(x, d0, a0, 0x19); return T3(g2, g1, g0, 0x18); }
AI void pair(I a0, I a1, I b0, I b1, I c0, I c1, I e0, I e1, I xb, I xc, I& rb, I& rc) {
  I d0 = _mm512_xor_si512(b0, c0), k = _mm512_and_si512(b0, c0), d1 = T3(b1, c1, k, 0x96), d2 = T3(b1, c1, k, 0xe8);
  rb = half(a0, a1, d0, d1, d2, xb); rc = half(e0, e1, d0, d1, d2, xc);
}
AI I push(I r, I idx, const uint64_t* in) { return _mm512_permutex2var_epi64(r, idx, _mm512_zextsi128_si512(_mm_loadl_epi64((const __m128i*)in))); }
}  // namespace

GWA_C void gwi_sgemm_14x32(int64_t kc, const void* a, const void* b, void* c, int64_t ldc, const void* next) { gemm<float>(kc, (const float*)a, (const float*)b, (float*)c, ldc, (const char*)next); }
GWA_C void gwi_dgemm_14x16(int64_t kc, const void* a, const void* b, void* c, int64_t ldc, const void* next) { gemm<double>(kc, (const double*)a, (const double*)b, (double*)c, ldc, (const char*)next); }
GWA_C void gwi_star_jacobi(const gwa_star_row* p, int64_t n) { star<0>(p, n); }
GWA_C void gwi_star_heat5(const gwa_star_row* p, int64_t n) { star<1>(p, n); }

GWA_C void gwi_life_b3s23(const gwa_life_col* p, int64_t rows) {
  const uint64_t *__restrict w0 = p->w0, *__restrict w1 = p->w1, *__restrict w2 = p->w2, *__restrict u0 = p->u0, *__restrict u1 = p->u1, *__restrict in = p->in;
  uint64_t *__restrict u2 = p->u2, *__restrict o = p->wn, *__restrict out = p->out; const I idx = _mm512_loadu_si512(p->idx); const int64_t pi = p->in_pitch, po = p->out_pitch;
  I a0, a1, b0, b1, c0, c1, e0, e1, r, s, f0, f1, g0, g1, x1, x2, xu;
  sum3(li(w0 - 8), li(w1 - 8), li(w2 - 8), a0, a1); x1 = li(w1); sum3(li(w0), x1, li(w2), b0, b1);
  sum3(li(u0 - 16), li(u1 - 16), li(u2 - 16), f0, f1); xu = li(u1 - 8); sum3(li(u0 - 8), xu, li(u2 - 8), g0, g1);
  for (int64_t v = 0; v < rows * 8; v += 16) {
    x2 = li(w1 + v + 8); sum3(li(w0 + v + 8), x2, li(w2 + v + 8), c0, c1); I x3 = li(w1 + v + 16); sum3(li(w0 + v + 16), x3, li(w2 + v + 16), e0, e1);
    pair(a0, a1, b0, b1, c0, c1, e0, e1, x1, x2, r, s); a0 = c0; a1 = c1; b0 = e0; b1 = e1; x1 = x3;
    _mm512_store_si512(u2 + v, r); _mm512_store_si512(u2 + v + 8, s);
    I y0 = li(u1 + v), y1 = li(u1 + v + 8), h0, h1, k0, k1, m, n; sum3(li(u0 + v), y0, r, h0, h1); sum3(li(u0 + v + 8), y1, s, k0, k1);
    pair(f0, f1, g0, g1, h0, h1, k0, k1, xu, y0, m, n); f0 = h0; f1 = h1; g0 = k0; g1 = k1; xu = y1;
    _mm_storel_epi64((__m128i*)out, _mm512_castsi512_si128(m)); _mm_storel_epi64((__m128i*)(out + po), _mm512_castsi512_si128(n)); out += 2 * po;
    m = push(m, idx, in); n = push(n, idx, in + pi); in += 2 * pi;
    _mm512_store_si512(o + v, m); _mm512_store_si512(o + v + 8, n);
  }
}

// The incumbent sort moves keys and values in two arrays, so these four have no counterpart there; they are the C++ twins of the assembly.
GWA_C void gwi_scatter_pack(const uint32_t* k, const uint32_t* v, int64_t n, uint64_t mask, uint32_t* o, uint64_t* d) { const int sh = __builtin_ctzll(mask); mask >>= sh; for (int64_t i = 0; i < n; i++) { const uint32_t a = k[i], p = o[(a >> sh) & mask]++; d[p] = a | uint64_t(v[i]) << 32; } }
GWA_C void gwi_scatter_kv(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint64_t* d) { const int sh = __builtin_ctzll(mask); mask >>= sh; for (int64_t i = 0; i < n; i++) { const uint64_t a = kv[i]; d[o[(a >> sh) & mask]++] = a; } }
GWA_C void gwi_scatter_unpack(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk, uint32_t* dv) { const int sh = __builtin_ctzll(mask); mask >>= sh; for (int64_t i = 0; i < n; i++) { const uint64_t a = kv[i]; const uint32_t p = o[(a >> sh) & mask]++; dk[p] = uint32_t(a); dv[p] = uint32_t(a >> 32); } }
GWA_C void gwi_scatter_keys(const uint32_t* k, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk) { const int sh = __builtin_ctzll(mask); mask >>= sh; for (int64_t i = 0; i < n; i++) { const uint32_t a = k[i]; dk[o[(a >> sh) & mask]++] = a; } }

// ---- small square matrices, the same algorithms as the assembly
namespace {
template <class T> struct Y;                             // 256-bit registers: two multiply-adds per cycle like 512-bit ones, but three loads, and no lower clock
template <> struct Y<float> { using V = __m256; static AI V l(__mmask8 m, const float* p) { return _mm256_maskz_loadu_ps(m, p); } static AI void s(__mmask8 m, float* p, V v) { _mm256_mask_storeu_ps(p, m, v); } static AI V b(float x) { return _mm256_set1_ps(x); } static AI V fma(V a, V b, V c) { return _mm256_fmadd_ps(a, b, c); } };
template <> struct Y<double> { using V = __m256d; static AI V l(__mmask8 m, const double* p) { return _mm256_maskz_loadu_pd(m, p); } static AI void s(__mmask8 m, double* p, V v) { _mm256_mask_storeu_pd(p, m, v); } static AI V b(double x) { return _mm256_set1_pd(x); } static AI V fma(V a, V b, V c) { return _mm256_fmadd_pd(a, b, c); } };
template <class T> struct X : Z<T> { using V = typename Z<T>::V; using M = __mmask16; static AI V l(M m, const T* p) { if constexpr (sizeof(T) == 4) return _mm512_maskz_loadu_ps(m, p); else return _mm512_maskz_loadu_pd((__mmask8)m, p); } static AI void s(M m, T* p, V v) { if constexpr (sizeof(T) == 4) _mm512_mask_storeu_ps(p, m, v); else _mm512_mask_storeu_pd(p, (__mmask8)m, v); } };

// one row of B and one row of C per register
template <class Q, class T, int N> AI void smm(const T* __restrict a, const T* __restrict b, T* __restrict c, int64_t count) {
  constexpr unsigned m = (1u << N) - 1;
  for (; count > 0; count--, a += N * N, b += N * N, c += N * N) {
    typename Q::V r[N], y[N];
#pragma clang loop unroll(full)
    for (int k = 0; k < N; k++) { y[k] = Q::l(m, b + k * N); r[k] = Q::b(0); }
#pragma clang loop unroll(full)
    for (int k = 0; k < N; k++)
#pragma clang loop unroll(full)
      for (int i = 0; i < N; i++) r[i] = Q::fma(Q::b(a[i * N + k]), y[k], r[i]);
#pragma clang loop unroll(full)
    for (int i = 0; i < N; i++) Q::s(m, c + i * N, r[i]);
  }
}
// a whole 4 x 4 matrix per register
AI void smm4(const float* a, const float* b, float* c, int64_t count) {
  for (; count > 0; count--, a += 16, b += 16, c += 16) {
    const V x = _mm512_loadu_ps(a); const auto row = [&](int k) { return _mm512_broadcast_f32x4(_mm_loadu_ps(b + 4 * k)); };
    V r = _mm512_fmadd_ps(_mm512_permute_ps(x, 0x00), row(0), _mm512_setzero_ps()); r = _mm512_fmadd_ps(_mm512_permute_ps(x, 0x55), row(1), r);
    r = _mm512_fmadd_ps(_mm512_permute_ps(x, 0xaa), row(2), r); _mm512_storeu_ps(c, _mm512_fmadd_ps(_mm512_permute_ps(x, 0xff), row(3), r));
  }
}
// 3 x 3: nine elements per register
AI void smm3(const float* a, const float* b, float* c, int64_t count) {
  const __mmask16 m = 511; const auto ia = [](int k) { return _mm512_setr_epi32(k, k, k, k + 3, k + 3, k + 3, k + 6, k + 6, k + 6, 0, 0, 0, 0, 0, 0, 0); }; const auto ib = [](int k) { k *= 3; return _mm512_setr_epi32(k, k + 1, k + 2, k, k + 1, k + 2, k, k + 1, k + 2, 0, 0, 0, 0, 0, 0, 0); };
  const I a0 = ia(0), a1 = ia(1), a2 = ia(2), b0 = ib(0), b1 = ib(1), b2 = ib(2);
  for (; count > 0; count--, a += 9, b += 9, c += 9) {
    const V x = _mm512_maskz_loadu_ps(m, a), y = _mm512_maskz_loadu_ps(m, b); V r = _mm512_fmadd_ps(_mm512_permutexvar_ps(a0, x), _mm512_permutexvar_ps(b0, y), _mm512_setzero_ps());
    r = _mm512_fmadd_ps(_mm512_permutexvar_ps(a1, x), _mm512_permutexvar_ps(b1, y), r); _mm512_mask_storeu_ps(c, m, _mm512_fmadd_ps(_mm512_permutexvar_ps(a2, x), _mm512_permutexvar_ps(b2, y), r));
  }
}
// 2 x 2: four matrices per register
AI void smm2(const float* a, const float* b, float* c, int64_t count) {
  const auto four = [](const float* a, const float* b, float* c, __mmask16 m) __attribute__((always_inline)) {
    const V x = _mm512_maskz_loadu_ps(m, a); const __m512d y = _mm512_castps_pd(_mm512_maskz_loadu_ps(m, b));
    const V r = _mm512_fmadd_ps(_mm512_moveldup_ps(x), _mm512_castpd_ps(_mm512_movedup_pd(y)), _mm512_setzero_ps()); _mm512_mask_storeu_ps(c, m, _mm512_fmadd_ps(_mm512_movehdup_ps(x), _mm512_castpd_ps(_mm512_permute_pd(y, 255)), r));
  };
  for (; count >= 4; count -= 4, a += 16, b += 16, c += 16) four(a, b, c, 0xffff);
  if (count > 0) four(a, b, c, (__mmask16)((1u << 4 * count) - 1));
}
}  // namespace
#define GWI_SMM(N, T, S, ...) GWA_C void gwi_smm##N##_##S(const void* pa, const void* pb, void* pc, int64_t count) { const T *a = (const T*)pa, *b = (const T*)pb; T* c = (T*)pc; __VA_ARGS__(a, b, c, count); }
GWI_SMM(2, float, f32, smm2) GWI_SMM(3, float, f32, smm3) GWI_SMM(4, float, f32, smm4) GWI_SMM(6, float, f32, smm<Y<float>, float, 6>) GWI_SMM(8, float, f32, smm<Y<float>, float, 8>)
GWI_SMM(12, float, f32, smm<X<float>, float, 12>) GWI_SMM(16, float, f32, smm<X<float>, float, 16>)
GWI_SMM(3, double, f64, smm<Y<double>, double, 3>) GWI_SMM(4, double, f64, smm<Y<double>, double, 4>) GWI_SMM(6, double, f64, smm<X<double>, double, 6>) GWI_SMM(8, double, f64, smm<X<double>, double, 8>)

// ---- elementary functions, four vectors per pass (the way src/dense maps activations), formulas of src/mathlib
namespace {
AI V k1(float x) { return _mm512_set1_ps(x); }
AI V fm(V a, V b, V c) { return _mm512_fmadd_ps(a, b, c); }
AI V vexp(V x) {
  x = _mm512_min_ps(k1(100.f), x); x = _mm512_max_ps(k1(-105.f), x);
  V n = _mm512_roundscale_ps(_mm512_mul_ps(x, k1(0x1.715476p+0f)), 8), r = fm(n, k1(-0x1.62e43p-1f), x); r = fm(n, k1(0x1.05c61p-29f), r);
  V p = k1(0x1.6ab6ccp-10f); p = fm(p, r, k1(0x1.123de4p-7f)); p = fm(p, r, k1(0x1.555864p-5f)); p = fm(p, r, k1(0x1.55548cp-3f)); p = fm(p, r, k1(0x1.fffffcp-2f)); p = fm(p, r, k1(1)); p = fm(p, r, k1(1));
  return _mm512_scalef_ps(p, n);
}
AI V vlog(V x) {
  V m = _mm512_getmant_ps(x, _MM_MANT_NORM_p75_1p5, _MM_MANT_SIGN_nan), e = _mm512_sub_ps(_mm512_getexp_ps(x), _mm512_getexp_ps(m)), r = _mm512_sub_ps(m, k1(1));
  V p = k1(-0x1.71e13ap-5f); p = fm(p, r, k1(0x1.acf0ecp-4f)); p = fm(p, r, k1(-0x1.0d97fep-3f)); p = fm(p, r, k1(0x1.28805p-3f)); p = fm(p, r, k1(-0x1.54efdep-3f)); p = fm(p, r, k1(0x1.996ab2p-3f)); p = fm(p, r, k1(-0x1.00004ep-2f)); p = fm(p, r, k1(0x1.5555a8p-2f)); p = fm(p, r, k1(-0x1p-1f));
  return fm(e, k1(0x1.62e43p-1f), fm(p, _mm512_mul_ps(r, r), r));
}
AI V vsin(V x, V& big) {
  big = _mm512_range_ps(big, x, 11);
  V t = fm(x, k1(0x1.45f306p-2f), k1(0x1.8p23f)), q = _mm512_sub_ps(t, k1(0x1.8p23f)), r = fm(q, k1(-0x1.921fb4p+1f), x); r = fm(q, k1(-0x1.4442dp-23f), r); r = fm(q, k1(-0x1.846988p-47f), r);
  V s = _mm512_mul_ps(r, r), p = k1(0x1.5dc992p-19f); p = fm(p, s, k1(-0x1.9f70eap-13f)); p = fm(p, s, k1(0x1.110ed6p-7f)); p = fm(p, s, k1(-0x1.55554cp-3f)); p = fm(fm(p, s, _mm512_setzero_ps()), r, r);
  return _mm512_castsi512_ps(_mm512_xor_si512(_mm512_castps_si512(p), _mm512_slli_epi32(_mm512_castps_si512(t), 31)));
}
template <class F> AI void map4(const float* x, float* y, int64_t n, F f) {
  int64_t i = 0;
  for (; i + 64 <= n; i += 64) { V a = f(_mm512_loadu_ps(x + i)), b = f(_mm512_loadu_ps(x + i + 16)), c = f(_mm512_loadu_ps(x + i + 32)), d = f(_mm512_loadu_ps(x + i + 48)); _mm512_storeu_ps(y + i, a); _mm512_storeu_ps(y + i + 16, b); _mm512_storeu_ps(y + i + 32, c); _mm512_storeu_ps(y + i + 48, d); }
  for (; i < n; i += 16) { const __mmask16 m = n - i >= 16 ? 0xffff : (__mmask16)((1u << (n - i)) - 1); _mm512_mask_storeu_ps(y + i, m, f(_mm512_maskz_loadu_ps(m, x + i))); }
}
}  // namespace
GWA_C int64_t gwi_exp_f32(const float* x, float* y, int64_t n) { map4(x, y, n, [](V v) { return vexp(v); }); return 0; }
GWA_C int64_t gwi_log_f32(const float* x, float* y, int64_t n) { map4(x, y, n, [](V v) { return vlog(v); }); return 0; }
GWA_C int64_t gwi_sin_f32(const float* x, float* y, int64_t n) { V big = _mm512_setzero_ps(); map4(x, y, n, [&](V v) { return vsin(v, big); }); return _mm512_cmp_ps_mask(big, k1(0x1p17f), _CMP_NLE_US) != 0; }
