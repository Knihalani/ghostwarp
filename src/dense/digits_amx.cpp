// digits_amx.cpp - fp32 to int8 digits, and blocks of 32 x 32 around the kernel of asmkern.
#include <immintrin.h>

#include "asmkern/asmkern.h"
#include "dense/digits.h"

namespace {
using namespace gw::dense;

constexpr double kLargestDigits = 0x7f7f7d;               // two less than 127 * (1 + 2^8 + 2^16), as the scale and the product with it are rounded to fp32

inline __mmask16 first16(int64_t n) { return n >= 16 ? 0xffff : n <= 0 ? 0 : __mmask16((1u << n) - 1); }
inline __m512i magnitude(__m512 x) { return _mm512_and_si512(_mm512_castps_si512(x), _mm512_set1_epi32(0x7fffffff)); }

// Fills in unit[] from largest[] and returns the factors that turn numbers into integers.
void scales_of(ChunkScales* s, float* factor) {
  for (int l = 0; l < 32; l++) {
    const float largest = _mm_cvtss_f32(_mm_castsi128_ps(_mm_cvtsi32_si128(int(s->largest[l]))));
    const bool usable = s->largest[l] != 0 && digits_possible(s->largest[l]);
    factor[l] = usable ? float(kLargestDigits / double(largest)) : 0.0f;
    s->unit[l] = usable ? 256.0 / double(factor[l]) : 0.0;
  }
}

// Numbers as integers whose bytes 2, 1, 0 are the digits d0, d1, d2: adding 0x80 to every byte carries out of the lower ones as needed.
inline __m512i digits_of(__m512 x, __m512 factor, __m512* squares) {
  const __m512i q = _mm512_cvtps_epi32(_mm512_mul_ps(x, factor));
  const __m512 f = _mm512_cvtepi32_ps(q);
  *squares = _mm512_fmadd_ps(f, f, *squares);
  const __m512i offset = _mm512_set1_epi32(0x808080);
  return _mm512_xor_si512(_mm512_add_epi32(q, offset), offset);
}

// Byte indices that collect digit p of two vectors of 16 numbers.
struct Gather {
  alignas(64) uint8_t steps[3][64], lanes[3][64];
  constexpr Gather() : steps(), lanes() {
    for (int p = 0; p < 3; p++) for (int i = 0; i < 64; i++) {
      const int byte = 2 - p;
      steps[p][i] = uint8_t((i & 16 ? 64 : 0) + i % 16 * 4 + byte);              // one after the other, the 32 bytes twice
      lanes[p][i] = uint8_t((i & 1 ? 64 : 0) + i / 4 * 4 + byte);                // alternating, each pair twice
    }
  }
};
constexpr Gather kGather;

void pack_a(const DigitChunk& c, ChunkScales* scales) {
  char* const dst = static_cast<char*>(c.dst);
  for (int64_t l = 0; l < 32; l++) {
    __m512i largest = _mm512_setzero_si512();
    if (l < c.lanes) {
      for (int64_t k = 0; k < c.steps; k += 16) {
        const float* const from = c.group[k / 64] + l * c.line + k % 64;
        largest = _mm512_max_epu32(largest, magnitude(_mm512_maskz_loadu_ps(first16(c.steps - k), from)));
      }
    }
    scales->largest[l] = _mm512_reduce_max_epu32(largest);
  }
  alignas(64) float factor[32];
  scales_of(scales, factor);
  for (int64_t l = 0; l < 32; l++) {
    const __m512 f = _mm512_set1_ps(factor[l]);
    __m512 squares = _mm512_setzero_ps();
    for (int64_t g = 0; g < 4; g++) {
      __m512i q[4];
      for (int64_t v = 0; v < 4; v++) {
        const __mmask16 here = l < c.lanes ? first16(c.steps - g * 64 - v * 16) : 0;
        q[v] = here ? digits_of(_mm512_maskz_loadu_ps(here, c.group[g] + l * c.line + v * 16), f, &squares) : _mm512_setzero_si512();
      }
      for (int p = 0; p < 3; p++) {
        const __m512i index = _mm512_load_si512(kGather.steps[p]);
        const __m512i low = _mm512_permutex2var_epi8(q[0], index, q[1]), high = _mm512_permutex2var_epi8(q[2], index, q[3]);
        _mm512_store_si512(dst + g * 6144 + p * 2048 + l * 64, _mm512_mask_blend_epi64(0xf0, low, high));
      }
    }
    scales->squares[l] = _mm512_reduce_add_ps(squares);
  }
}

void pack_b(const DigitChunk& c, ChunkScales* scales) {
  char* const dst = static_cast<char*>(c.dst);
  const __mmask16 lanes[2] = {first16(c.lanes), first16(c.lanes - 16)};
  __m512i largest[2] = {_mm512_setzero_si512(), _mm512_setzero_si512()};
  for (int64_t k = 0; k < c.steps; k++) {
    const float* const from = c.group[k / 64] + k % 64 * c.line;
    for (int h = 0; h < 2; h++) largest[h] = _mm512_max_epu32(largest[h], magnitude(_mm512_maskz_loadu_ps(lanes[h], from + 16 * h)));
  }
  for (int h = 0; h < 2; h++) _mm512_storeu_si512(scales->largest + 16 * h, largest[h]);
  alignas(64) float factor[32];
  scales_of(scales, factor);
  const __m512 f[2] = {_mm512_load_ps(factor), _mm512_load_ps(factor + 16)};
  __m512 squares[2] = {_mm512_setzero_ps(), _mm512_setzero_ps()};
  for (int64_t k = 0; k < kDigitChunk; k += 4) {
    for (int h = 0; h < 2; h++) {
      __m512i q[4];
      for (int64_t s = 0; s < 4; s++) {
        const float* const from = c.group[k / 64] + (k % 64 + s) * c.line + 16 * h;
        q[s] = k + s < c.steps ? digits_of(_mm512_maskz_loadu_ps(lanes[h], from), f[h], &squares[h]) : _mm512_setzero_si512();
      }
      for (int p = 0; p < 3; p++) {
        const __m512i index = _mm512_load_si512(kGather.lanes[p]);
        const __m512i first = _mm512_permutex2var_epi8(q[0], index, q[1]), second = _mm512_permutex2var_epi8(q[2], index, q[3]);
        _mm512_store_si512(dst + h * 12288 + k / 64 * 3072 + p * 1024 + k % 64 / 4 * 64, _mm512_mask_blend_epi8(0xccccccccccccccccull, first, second));
      }
    }
  }
  for (int h = 0; h < 2; h++) _mm512_storeu_ps(scales->squares + 16 * h, squares[h]);
}

// Chunk by chunk, the two halves of the lanes of B in turn. A call reads out what the previous one left in `tiles`.
void block(const DigitBlock& x) {
  alignas(64) int32_t tiles[6 * 256];
  alignas(64) double sum[2][32 * 16];
  const gwa_i8x6_fn kernel = gw::asmkern::kernels().gemm_i8x6;
  const int64_t calls = 2 * x.chunks;
  gwa_i8x6_call c{};
  c.tiles = tiles;
  for (int64_t n = 0; n <= calls; n++) {
    if (n > 0) {
      const int64_t chunk = (n - 1) / 2, half = (n - 1) % 2;
      c.out = sum[half];
      c.row_scale = x.note_a->unit[chunk];
      c.col_scale = x.note_b->unit[chunk] + 16 * half;
      c.first = chunk == 0;
    }
    if (n < calls) {
      c.a = reinterpret_cast<const int8_t*>(x.a + n / 2 * kDigitChunkBytes);
      c.b = reinterpret_cast<const int8_t*>(x.b + n / 2 * kDigitChunkBytes + n % 2 * 12288);
      const int64_t from = x.next_b_lines * n / calls, lines = x.next_b_lines * (n + 1) / calls - from;
      c.next_b = x.next_b + from * 64;
      c.next_b_lines = c.next_lines = lines < 48 ? lines : 48;
      if (x.next_c) {
        for (int64_t r = 32 * n / calls; r < 32 * (n + 1) / calls; r++) {
          const char* const row = x.next_c + r * x.next_c_row;
          _mm_prefetch(row, _MM_HINT_T1);
          _mm_prefetch(row + 64, _MM_HINT_T1);
          _mm_prefetch(row + 127, _MM_HINT_T1);
        }
      }
    } else {
      c.a = nullptr;                                      // nothing but the readout
    }
    kernel(&c);
  }
  for (int64_t r = 0; r < 32; r++) {
    for (int h = 0; h < 2; h++) {
      const __m256 low = _mm512_cvtpd_ps(_mm512_load_pd(sum[h] + r * 16)), high = _mm512_cvtpd_ps(_mm512_load_pd(sum[h] + r * 16 + 8));
      _mm512_store_ps(x.out + r * 32 + h * 16, _mm512_insertf32x8(_mm512_castps256_ps512(low), high, 1));
    }
  }
}

}  // namespace

namespace gw::dense {
constinit const DigitKernels kDigitsAmx = {pack_a, pack_b, block};
}
