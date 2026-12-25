// bf16_avx512.cpp - the bf16 kernels for processors without AMX: TDPBF16PS spelled out with fused multiply-adds.
#include <immintrin.h>

#include "dense/bf16.h"

namespace {
// VCVTNEPS2BF16 without AVX512-BF16: denormals become zero, NaNs quiet, the rest is rounded to nearest even.
inline __m256i round_to_bf16(__m512 x) {
  const __m512i bits = _mm512_castps_si512(x), sign = _mm512_and_si512(bits, _mm512_set1_epi32(int(0x80000000u)));
  const __m512i odd = _mm512_and_si512(_mm512_srli_epi32(bits, 16), _mm512_set1_epi32(1));
  __m512i rounded = _mm512_add_epi32(bits, _mm512_add_epi32(odd, _mm512_set1_epi32(0x7fff)));
  rounded = _mm512_mask_mov_epi32(rounded, _mm512_testn_epi32_mask(bits, _mm512_set1_epi32(0x7f800000)), sign);
  rounded = _mm512_mask_or_epi32(rounded, _mm512_cmp_ps_mask(x, x, _CMP_UNORD_Q), bits, _mm512_set1_epi32(0x00400000));
  return _mm512_cvtepi32_epi16(_mm512_srli_epi32(rounded, 16));
}
}  // namespace
#include "dense/bf16_split512.h"

namespace {

// out[r][n] += tile product of one group, for 4 rows r and 32 lanes n.
inline void add_product(const int32_t* a, const char* b, float* out) {
  const __m512i odd_step = _mm512_set1_epi32(int(0xffff0000u));
  __m512 even[4][2], odd[4][2];
#pragma clang loop unroll(full)
  for (int r = 0; r < 4; r++) even[r][0] = even[r][1] = odd[r][0] = odd[r][1] = _mm512_setzero_ps();
  for (int pair = 0; pair < 16; pair++) {
#pragma clang loop unroll(full)
    for (int half = 0; half < 2; half++) {
      const __m512i y = _mm512_load_si512(b + half * 1024 + pair * 64);
      const __m512 y0 = _mm512_castsi512_ps(_mm512_slli_epi32(y, 16)), y1 = _mm512_castsi512_ps(_mm512_and_si512(y, odd_step));
#pragma clang loop unroll(full)
      for (int r = 0; r < 4; r++) {
        const __m512i x = _mm512_set1_epi32(a[r * 16 + pair]);
        even[r][half] = _mm512_fmadd_ps(_mm512_castsi512_ps(_mm512_slli_epi32(x, 16)), y0, even[r][half]);
        odd[r][half] = _mm512_fmadd_ps(_mm512_castsi512_ps(_mm512_and_si512(x, odd_step)), y1, odd[r][half]);
      }
    }
  }
#pragma clang loop unroll(full)
  for (int r = 0; r < 4; r++) {
#pragma clang loop unroll(full)
    for (int half = 0; half < 2; half++) {
      float* const p = out + r * 32 + half * 16;
      _mm512_store_ps(p, _mm512_add_ps(_mm512_load_ps(p), _mm512_add_ps(even[r][half], odd[r][half])));
    }
  }
}

template <int kParts> void block(const Bf16Block& c) {
  const unsigned saved = _mm_getcsr();
  _mm_setcsr(0x9fc0);                                          // denormals are zero, results are flushed, no exceptions, as in the tile unit
  for (int i = 0; i < 32 * 32; i += 16) _mm512_store_ps(c.out + i, _mm512_setzero_ps());
  for (int64_t g = 0; g < c.groups; g++) {
    const char* const a = static_cast<const char*>(c.a) + g * kParts * kTiles;
    const char* const b = static_cast<const char*>(c.b) + g * kParts * kTiles;
    for (int n = 0; n < (kParts == 1 ? 1 : 3); n++) {
      const PartProduct p = kParts == 1 ? PartProduct{0, 0} : kTwoParts[n];
      for (int r = 0; r < 32; r += 4) add_product(reinterpret_cast<const int32_t*>(a + p.a * kTiles + r * 64), b + p.b * kTiles, c.out + r * 32);
    }
  }
  _mm_setcsr(saved);
}

}  // namespace

namespace gw::dense {
constinit const Bf16Kernels kBf16Avx512 = {split_a, split_b, {block<1>, block<2>, nullptr}};
}
