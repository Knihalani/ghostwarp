// kernel_abi.h - calling conventions of the generated kernels. C types only: shared by the library, the tests, the C++ references and the tuner.
//
// All kernels are System V functions without stack use (some save rbx rbp r12-r15), leave MXCSR alone, never read or write outside the described memory, and
// do not execute vzeroupper (callers are AVX-512 code). Prefetches may go anywhere.
#pragma once
#include <stdint.h>

// ---- EXACT GEMM block: 14 rows x 2 vectors, C (+)= A B, one FMA per product in ascending k.
// a: kc x 14 packed, b: kc x (2 vectors) packed and 64-byte aligned, ldc in BYTES, next: address prefetched to L2, 64 bytes per 4 steps (or any address).
typedef void (*gwa_gemm_fn)(int64_t kc, const void* a, const void* b, void* c, int64_t ldc_bytes, const void* next);

// ---- time tiling (src/timetile): one ring row, launches t+2l and t+2l+1 for lane l, columns kept in registers. Star stencils of radius 1.
// Column i:  a = f(w1[i-1], w1[i], w1[i+1], w0[i], w2[i]);  u2[i] = a;
//            b = f(u1[i-2], u1[i-1], u1[i], u0[i-1], u2[i-1]);  out[i] = b[0];  wn[i] = permute(b, idx, in[i])
// with f(W, C, E, N, S). Pointers are to column 0; vectors are 64-byte aligned.
struct gwa_star_row {
  const float *w0, *w1, *w2, *u0, *u1;
  float *u2, *wn;
  const float* in;
  float* out;
  const void* idx;      // 16 x int32 for vpermt2ps: (b, broadcast in[i])
  const float* coef;    // kernel specific scalars
};
typedef void (*gwa_star_fn)(const struct gwa_star_row* p, int64_t n);

// ---- time tiling of outer-totalistic automata on bit planes: th rows of one word column, phases A and B (see life.cpp for the reference)
struct gwa_life_col {
  const uint64_t *w0, *w1, *w2, *u0, *u1;   // vectors of 8 words; row v of phase A is at w?[v-1..v+1], of phase B at u?[v-2..v]
  uint64_t *u2, *wn;                        // u2[v] = A(v); wn[v] = permute(B(v), idx, in[v])
  const uint64_t* in; int64_t in_pitch;     // pitches in words
  uint64_t* out; int64_t out_pitch;         // out[v] = B(v)[0]
  const void* idx;                          // 8 x int64 for vpermt2q
};
typedef void (*gwa_life_fn)(const struct gwa_life_col* p, int64_t rows);   // rows even

// ---- one pass of a stable radix sort: for i < n: p = o[digit(key i)]++; element i goes to slot p. digit = pext(key, mask) for a contiguous mask of the key.
// A pair is key | value << 32, so a pass moves one word per element. The passes of a sort by key: pack, kv ..., unpack.
typedef void (*gwa_scatter_pack_fn)(const uint32_t* k, const uint32_t* v, int64_t n, uint64_t mask, uint32_t* o, uint64_t* dst);
typedef void (*gwa_scatter_kv_fn)(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint64_t* dst);
typedef void (*gwa_scatter_unpack_fn)(const uint64_t* kv, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk, uint32_t* dv);
typedef void (*gwa_scatter_keys_fn)(const uint32_t* k, int64_t n, uint64_t mask, uint32_t* o, uint32_t* dk);

// ---- count products C[i] = A[i] * B[i] of small square matrices, row-major, contiguous (stride n * n). One rounding per multiply-add, k ascending from +0:
// the result of the scalar loop c = fma(a[i][k], b[k][j], c). C must not overlap A or B.
typedef void (*gwa_smm_fn)(const void* a, const void* b, void* c, int64_t count);

// ---- y[i] = f(x[i]) for any n and alignment; x == y is allowed. Returns 0, or for sin: nonzero if some |x| > 2^17 (those elements of y are wrong and need
// a reduction with more digits of pi; NaN and the rest are right).
typedef int64_t (*gwa_map_fn)(const float* x, float* y, int64_t n);

// ---- FP32 GEMM in int8 digits on AMX: one 32 x 16 block of C from 256 values of k. A value is d0 * 2^16 + d1 * 2^8 + d2; the products with p + q <= 2 are formed.
//   a: step k (64 values) digit p rows 16 h ..: a + 6144 k + 2048 p + 1024 h, 16 rows of 64 bytes.   b: digit q: b + 3072 k + 1024 q, rows of 16 columns x 4 values.
//   tiles: 6 x 256 int32, tile 2 (p + q) + h. On entry the sums of the block before, whose readout happens on the way; on return those of this block.
// Readout: T = ((w0 * 2^16 + w1 * 2^8 + w2) * col_scale[j]) * row_scale[i]; out[16 i + j] = first ? T : out[16 i + j] + T, in fp64.
// The caller has loaded a palette 1 configuration in which tiles 0 .. 7 have 16 rows of 64 bytes. a, b, tiles and out are 64-byte aligned.
struct gwa_i8x6_call {
  const int8_t *a, *b;                              // a == null: only the readout
  int32_t* tiles;
  double* out; const double *row_scale, *col_scale; // out == null: no block before this one
  int64_t first;
  const char *next_b, *next_a;                      // prefetch into L2 during the call: line i < next_b_lines at next_b + 64 i, i < next_lines at next_a + 64 i; at most 48
  int64_t next_b_lines, next_lines;
};
typedef void (*gwa_i8x6_fn)(const struct gwa_i8x6_call* c);
