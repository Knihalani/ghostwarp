// bf16_split512.h - fp32 to sums of bf16 with AVX-512, for the files that define `round_to_bf16(__m512) -> __m256i`.
// Everything has internal linkage: the including files are compiled for different instruction sets.
#pragma once
#include <immintrin.h>

#include "dense/bf16.h"

namespace {
using namespace gw::dense;

inline __mmask16 first16(int64_t n) { return n >= 16 ? 0xffff : n <= 0 ? 0 : __mmask16((1u << n) - 1); }
inline __m512i magnitude(__m512 x) { return _mm512_and_si512(_mm512_castps_si512(x), _mm512_set1_epi32(0x7fffffff)); }

// The parts of 16 numbers. Remainders are exact: they have at most 16 significant bits.
template <int kParts> inline void split16(__m512 x, __m256i* part) {
  if constexpr (kParts == 1) {
    part[0] = round_to_bf16(x);
  } else {
    const auto widen = [](__m256i p) { return _mm512_castsi512_ps(_mm512_slli_epi32(_mm512_cvtepu16_epi32(p), 16)); };
    // Finite numbers that would be rounded to infinity start from the largest bf16 number. Infinities and NaNs must not leave a remainder.
    const __mmask16 finite = _mm512_cmplt_epu32_mask(magnitude(x), _mm512_set1_epi32(0x7f800000));
    const __mmask16 too_large = _mm512_mask_cmpge_epu32_mask(finite, magnitude(x), _mm512_set1_epi32(0x7f7f8000));
    __m512 first = x;
    if (__builtin_expect(too_large != 0, 0)) {
      const __m512i sign = _mm512_and_si512(_mm512_castps_si512(x), _mm512_set1_epi32(int(0x80000000u)));
      first = _mm512_mask_mov_ps(x, too_large, _mm512_castsi512_ps(_mm512_or_si512(sign, _mm512_set1_epi32(0x7f7f0000))));
    }
    part[0] = round_to_bf16(first);
    __m512 rest = _mm512_maskz_sub_ps(finite, x, widen(part[0]));
    part[1] = round_to_bf16(rest);
    if constexpr (kParts > 2) {
      rest = _mm512_sub_ps(rest, widen(part[1]));
      part[2] = round_to_bf16(rest);
    }
  }
}

template <int kParts> void split_a_parts(const SplitPanel& s) {
  char* const dst = static_cast<char*>(s.dst);
  for (int64_t lane = 0; lane < 32; lane++) {
    char* const to = dst + (lane >> 4) * 1024 + (lane & 15) * 64;
    const float* const from = s.src + lane * s.line;
    __m512i largest = _mm512_setzero_si512();
    for (int64_t k = 0; k < s.steps; k += kGroup) {
      const int64_t left = lane < s.lanes ? s.steps - k : 0;
      const __m512 lo = left >= 16 ? _mm512_loadu_ps(from + k) : _mm512_maskz_loadu_ps(first16(left), from + k);
      const __m512 hi = left >= 32 ? _mm512_loadu_ps(from + k + 16) : _mm512_maskz_loadu_ps(first16(left - 16), from + k + 16);
      largest = _mm512_max_epu32(largest, _mm512_max_epu32(magnitude(lo), magnitude(hi)));
      __m256i l[3], h[3];
      split16<kParts>(lo, l);
      split16<kParts>(hi, h);
      for (int part = 0; part < kParts; part++) _mm512_store_si512(to + (k / kGroup * kParts + part) * kTiles, _mm512_inserti64x4(_mm512_castsi256_si512(l[part]), h[part], 1));
    }
    if (s.lane_largest && lane < s.lanes) {
      const uint32_t here = _mm512_reduce_max_epu32(largest);
      if (here > s.lane_largest[lane]) s.lane_largest[lane] = here;
    }
  }
}

template <int kParts> void split_b_parts(const SplitPanel& s) {
  char* const dst = static_cast<char*>(s.dst);
  const __mmask16 lanes[2] = {first16(s.lanes), first16(s.lanes - 16)};
  const __m512i interleave = _mm512_set_epi16(31, 15, 30, 14, 29, 13, 28, 12, 27, 11, 26, 10, 25, 9, 24, 8, 23, 7, 22, 6, 21, 5, 20, 4, 19, 3, 18, 2, 17, 1, 16, 0);
  __m512i largest[2] = {_mm512_setzero_si512(), _mm512_setzero_si512()};
  const int64_t rounded = (s.steps + kGroup - 1) / kGroup * kGroup;
  for (int64_t k = 0; k < rounded; k += 2) {
    char* const to = dst + k / kGroup * kParts * kTiles + k % kGroup / 2 * 64;
    const float* const from = s.src + k * s.line;
    if (k + 17 < s.steps) {
      for (int64_t ahead = 16; ahead < 18; ahead++) {
        _mm_prefetch(reinterpret_cast<const char*>(from + ahead * s.line), _MM_HINT_T0);
        _mm_prefetch(reinterpret_cast<const char*>(from + ahead * s.line + 16), _MM_HINT_T0);
      }
    }
    for (int half = 0; half < 2; half++) {
      const __m512 even = k < s.steps ? _mm512_maskz_loadu_ps(lanes[half], from + 16 * half) : _mm512_setzero_ps();
      const __m512 odd = k + 1 < s.steps ? _mm512_maskz_loadu_ps(lanes[half], from + s.line + 16 * half) : _mm512_setzero_ps();
      largest[half] = _mm512_max_epu32(largest[half], _mm512_max_epu32(magnitude(even), magnitude(odd)));
      __m256i e[3], o[3];
      split16<kParts>(even, e);
      split16<kParts>(odd, o);
      for (int part = 0; part < kParts; part++) {
        const __m512i both = _mm512_inserti64x4(_mm512_castsi256_si512(e[part]), o[part], 1);
        _mm512_store_si512(to + part * kTiles + half * 1024, _mm512_permutexvar_epi16(interleave, both));
      }
    }
  }
  if (s.lane_largest) {
    for (int half = 0; half < 2; half++) {
      _mm512_storeu_si512(s.lane_largest + 16 * half, _mm512_max_epu32(largest[half], _mm512_loadu_si512(s.lane_largest + 16 * half)));
    }
  }
}

void split_a(const SplitPanel& s) { return s.parts == 1 ? split_a_parts<1>(s) : s.parts == 2 ? split_a_parts<2>(s) : split_a_parts<3>(s); }
void split_b(const SplitPanel& s) { return s.parts == 1 ? split_b_parts<1>(s) : s.parts == 2 ? split_b_parts<2>(s) : split_b_parts<3>(s); }
}  // namespace
