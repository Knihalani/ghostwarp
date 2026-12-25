// gemm_i8x6.cpp - the AMX kernel of an fp32 GEMM in int8 digits (ABI and layouts: kernel_abi.h, scalar version: reference.h i8x6).
//
// 48 tile products of 16 cycles each leave the vector ports idle, and the previous block's 32 rows have to be converted to fp64 anyway, so both run at the same time.
// Two things made this kernel faster than the straightforward loop with the same products, the same readout and the same bits:
//   One tile buffer. The previous block is read out of the memory that this block's tiles are stored to at the end. Two alternating buffers, the obvious way to keep
//     them apart, need 6 KB more of an L1 cache that already has to hold 24 KB of A, 12 KB of B and 4 KB of `out`.
//   Straight code. Products, rows and prefetches have fixed slots: no counters, no branches except for the end of the prefetch range.
// The order of the products, the distribution of the rows over the slots, their order and the order of the stores were searched as well, inside a whole GEMM: all
// variants with one buffer were equally fast within the noise, so the choices below are plain ones.
#include <immintrin.h>

#include <cstddef>
#include <utility>

#include "kernel_abi.h"

namespace {
#define GWA_INLINE __attribute__((always_inline))

constexpr int kProducts = 12, kSteps = 4, kRows = 32;
struct Product { int p, h, q; };                       // digit p of rows 16 h .. 16 h + 15 of A times digit q of B
constexpr Product kOrder[kProducts] = {{2, 0, 0}, {2, 1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 0, 0}, {0, 1, 0}, {0, 1, 2}, {0, 0, 2}, {0, 0, 1}, {0, 1, 1}, {1, 1, 1}, {1, 0, 1}};
constexpr int rows_before(int slot) { return slot - slot / 3; }   // rows read out before slot: slots 0 1 - 3 4 - 6 7 - ...
static_assert(rows_before(kSteps * kProducts) == kRows);

// Tile values are exact integers w0 * 2^16 + w1 * 2^8 + w2 below 2^53, so only the two multiplications and the addition round.
GWA_INLINE inline void read_row(const gwa_i8x6_call& c, int r, __m512d col_lo, __m512d col_hi, bool first) {
  const int32_t* w = c.tiles + r / 16 * 256 + r % 16 * 16;
  const auto value = [&](int j) GWA_INLINE {
    const auto digit = [&](int k) GWA_INLINE { return _mm512_cvtepi32_pd(_mm256_load_si256(reinterpret_cast<const __m256i*>(w + k * 512 + j))); };
    return _mm512_fmadd_pd(digit(0), _mm512_set1_pd(65536.0), _mm512_fmadd_pd(digit(1), _mm512_set1_pd(256.0), digit(2)));
  };
  const __m512d row = _mm512_set1_pd(c.row_scale[r]);
  __m512d lo = _mm512_mul_pd(_mm512_mul_pd(value(0), col_lo), row), hi = _mm512_mul_pd(_mm512_mul_pd(value(8), col_hi), row);
  double* out = c.out + r * 16;
  if (!first) lo = _mm512_add_pd(lo, _mm512_load_pd(out)), hi = _mm512_add_pd(hi, _mm512_load_pd(out + 8));
  _mm512_store_pd(out, lo);
  _mm512_store_pd(out + 8, hi);
}

enum Readout { kNone, kFirst, kAdd };

template <Readout R> void block(const gwa_i8x6_call& call) {
  const gwa_i8x6_call c = call;
  const __m512d col_lo = R == kNone ? _mm512_setzero_pd() : _mm512_loadu_pd(c.col_scale), col_hi = R == kNone ? _mm512_setzero_pd() : _mm512_loadu_pd(c.col_scale + 8);
  int64_t line = 0;
  _tile_zero(0); _tile_zero(1); _tile_zero(2); _tile_zero(3); _tile_zero(4); _tile_zero(5);   // tile 2 (p + q) + h
  const auto slot = [&]<int S>() GWA_INLINE {
    constexpr int i = S % kProducts, k = S / kProducts;
    constexpr Product now = kOrder[i], before = kOrder[(i + kProducts - 1) % kProducts];
    if constexpr (i == 0 || now.q != before.q) _tile_loadd(7, c.b + k * 3072 + now.q * 1024, 64);
    if constexpr (i == 0 || now.p != before.p || now.h != before.h) _tile_loadd(6, c.a + k * 6144 + now.p * 2048 + now.h * 1024, 64);
    constexpr int t = 2 * (now.p + now.q) + now.h;
    if constexpr (t == 0) _tile_dpbssd(0, 6, 7);
    if constexpr (t == 1) _tile_dpbssd(1, 6, 7);
    if constexpr (t == 2) _tile_dpbssd(2, 6, 7);
    if constexpr (t == 3) _tile_dpbssd(3, 6, 7);
    if constexpr (t == 4) _tile_dpbssd(4, 6, 7);
    if constexpr (t == 5) _tile_dpbssd(5, 6, 7);
    if constexpr (R != kNone && rows_before(S + 1) > rows_before(S)) read_row(c, rows_before(S), col_lo, col_hi, R == kFirst);
    if (line < c.next_lines) { _mm_prefetch((line < c.next_b_lines ? c.next_b : c.next_a) + line * 64, _MM_HINT_T1); line++; }
  };
  [&]<int... S>(std::integer_sequence<int, S...>) GWA_INLINE { (slot.template operator()<S>(), ...); }(std::make_integer_sequence<int, kSteps * kProducts>());
  _tile_stored(0, c.tiles, 64); _tile_stored(1, c.tiles + 256, 64); _tile_stored(2, c.tiles + 512, 64);
  _tile_stored(3, c.tiles + 768, 64); _tile_stored(4, c.tiles + 1024, 64); _tile_stored(5, c.tiles + 1280, 64);
}
}  // namespace

extern "C" __attribute__((visibility("hidden"))) void gwi_gemm_i8x6(const gwa_i8x6_call* c) {
  if (c->a) return !c->out ? block<kNone>(*c) : c->first ? block<kFirst>(*c) : block<kAdd>(*c);
  const __m512d lo = _mm512_loadu_pd(c->col_scale), hi = _mm512_loadu_pd(c->col_scale + 8);   // only the readout, after the last block
  for (int r = 0; r < kRows; r++) read_row(*c, r, lo, hi, c->first);
}
