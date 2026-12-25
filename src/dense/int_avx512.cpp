// int_avx512.cpp - integer kernels for AVX-512 without AMX. The layouts are those of int_generic.cpp.
#include <immintrin.h>

#include "dense/int_kernels.h"

namespace {
using namespace gw::dense;

inline __mmask16 first16(int64_t n) { return n >= 16 ? 0xffff : n <= 0 ? 0 : __mmask16((1u << n) - 1); }

// kRows rows of the block; products of pairs of 16-bit numbers or of 32-bit numbers.
template <bool kPairs, int kRows> inline void rows(const char* a, const char* b, int64_t lines, int32_t* out) {
  __m512i sum[kRows][2];
#pragma clang loop unroll(full)
  for (int r = 0; r < kRows; r++) sum[r][0] = sum[r][1] = _mm512_setzero_si512();
  for (int64_t l = 0; l < lines; l++, a += 128, b += 128) {
    const __m512i y0 = _mm512_load_si512(b), y1 = _mm512_load_si512(b + 64);
#pragma clang loop unroll(full)
    for (int r = 0; r < kRows; r++) {
      const __m512i x = _mm512_set1_epi32(reinterpret_cast<const int32_t*>(a)[r]);
      sum[r][0] = _mm512_add_epi32(sum[r][0], kPairs ? _mm512_madd_epi16(x, y0) : _mm512_mullo_epi32(x, y0));
      sum[r][1] = _mm512_add_epi32(sum[r][1], kPairs ? _mm512_madd_epi16(x, y1) : _mm512_mullo_epi32(x, y1));
    }
  }
#pragma clang loop unroll(full)
  for (int r = 0; r < kRows; r++) {
    _mm512_store_si512(out + r * 32, sum[r][0]);
    _mm512_store_si512(out + r * 32 + 16, sum[r][1]);
  }
}
template <bool kPairs> void block(const IntBlock& c) {
  const int64_t lines = c.groups * (kPairs ? kIntGroup / 2 : kIntGroup);
  const char *a = static_cast<const char*>(c.a), *b = static_cast<const char*>(c.b);
  rows<kPairs, 12>(a, b, lines, c.out);
  rows<kPairs, 12>(a + 12 * 4, b, lines, c.out + 12 * 32);
  rows<kPairs, 8>(a + 24 * 4, b, lines, c.out + 24 * 32);
}

void sum_block(const IntSum& s) {
  const __mmask16 lo = first16(s.n), hi = first16(s.n - 16);
  for (int32_t i = 0; i < s.m; i++) {
    int32_t* const c = s.c + i * s.c_row;
    __m512i x = _mm512_load_si512(s.block + i * 32), y = _mm512_load_si512(s.block + i * 32 + 16);
    if (s.add) {
      x = _mm512_add_epi32(x, _mm512_maskz_loadu_epi32(lo, c));
      y = _mm512_add_epi32(y, _mm512_maskz_loadu_epi32(hi, c + 16));
    }
    _mm512_mask_storeu_epi32(c, lo, x);
    _mm512_mask_storeu_epi32(c + 16, hi, y);
  }
}

}  // namespace

namespace gw::dense {
constinit const IntKernels kIntAvx512 = {
    kIntGroup * 32 * 2, {nullptr, nullptr}, {nullptr, nullptr}, {block<true>, block<true>, block<true>}, nullptr, nullptr, block<false>, sum_block};
}
