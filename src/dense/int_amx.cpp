// int_amx.cpp - integer kernels for AMX.
//
// 8-bit panels: [group of 64 steps][half of the lanes] tiles of 16 rows x 64 bytes.
//   of A: tile row = lane, one byte per step        of B: tile row = 4 steps, tile columns = lanes, their 4 steps side by side
// 32-bit numbers are sums of four bytes, a = sum a_i 2^8i, so that modulo 2^32 a product is the sum of ten products of bytes, those with i + j <= 3:
// panels are [group][byte i][half of the lanes].
#include <immintrin.h>

#include "dense/int_kernels.h"
#include "dense/tiles.h"

namespace {
using namespace gw::dense;

constexpr int64_t kTile = 1024;

inline __mmask64 first64(int64_t n) { return n >= 64 ? ~0ull : n <= 0 ? 0 : (1ull << n) - 1; }
inline __mmask16 first16(int64_t n) { return n >= 16 ? 0xffff : n <= 0 ? 0 : __mmask16((1u << n) - 1); }

void pack_a8(const IntPanel& p) {
  const auto* const src = static_cast<const uint8_t*>(p.src);
  auto* const dst = static_cast<uint8_t*>(p.dst);
  for (int64_t k = 0; k < p.steps; k += kIntGroup) {
    for (int64_t l = 0; l < 32; l++) {
      uint8_t* const to = dst + k / kIntGroup * 2 * kTile + l * 64;
      const uint8_t* const from = src + l * p.lane + k * p.step;
      const __mmask64 here = l < p.lanes ? first64(p.steps - k) : 0;
      if (p.step == 1) {
        _mm512_store_si512(to, _mm512_maskz_loadu_epi8(here, from));
      } else {
        for (int64_t s = 0; s < 64; s++) to[s] = here >> s & 1 ? from[s * p.step] : 0;
      }
    }
  }
}

// Four rows of 16 numbers to 16 columns of 4: bytes 0 1 2 3 of a dword come from the four rows.
inline __m512i four_steps(__m128i r0, __m128i r1, __m128i r2, __m128i r3) {
  const __m512i rows = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_set_m128i(r1, r0)), _mm256_set_m128i(r3, r2), 1);
  alignas(64) static constexpr uint8_t kIndex[64] = {
      0, 16, 32, 48, 1, 17, 33, 49, 2,  18, 34, 50, 3,  19, 35, 51, 4,  20, 36, 52, 5,  21, 37, 53, 6,  22, 38, 54, 7,  23, 39, 55,
      8, 24, 40, 56, 9, 25, 41, 57, 10, 26, 42, 58, 11, 27, 43, 59, 12, 28, 44, 60, 13, 29, 45, 61, 14, 30, 46, 62, 15, 31, 47, 63};
  return _mm512_permutexvar_epi8(_mm512_load_si512(kIndex), rows);
}

void pack_b8(const IntPanel& p) {
  const auto* const src = static_cast<const uint8_t*>(p.src);
  auto* const dst = static_cast<uint8_t*>(p.dst);
  const int64_t rounded = (p.steps + kIntGroup - 1) / kIntGroup * kIntGroup;
  for (int64_t k = 0; k < rounded; k += 4) {
    for (int half = 0; half < 2; half++) {
      const __mmask16 lanes = first16(p.lanes - 16 * half);
      __m128i row[4];
      for (int s = 0; s < 4; s++) {
        const uint8_t* const from = src + (k + s) * p.step + 16 * half * p.lane;
        if (k + s >= p.steps) {
          row[s] = _mm_setzero_si128();
        } else if (p.lane == 1) {
          row[s] = _mm_maskz_loadu_epi8(lanes, from);
        } else {
          alignas(16) uint8_t bytes[16];
          for (int l = 0; l < 16; l++) bytes[l] = lanes >> l & 1 ? from[l * p.lane] : 0;
          row[s] = _mm_load_si128(reinterpret_cast<const __m128i*>(bytes));
        }
      }
      _mm512_store_si512(dst + k / kIntGroup * 2 * kTile + half * kTile + k % kIntGroup / 4 * 64, four_steps(row[0], row[1], row[2], row[3]));
    }
  }
}

template <ByteTypes kTypes, int kTo, int kA, int kB> GW_TILE void add_product() {
  if constexpr (kTypes == kS8S8) _tile_dpbssd(kTo, kA, kB);
  if constexpr (kTypes == kU8U8) _tile_dpbuud(kTo, kA, kB);
  if constexpr (kTypes == kU8S8) _tile_dpbusd(kTo, kA, kB);
}

// Adds the products of `groups` tiles at a and b, `stride` bytes apart, to the accumulators.
template <ByteTypes kTypes, class Prefetch> GW_TILE void add_groups(const char* a, const char* b, int64_t stride, int64_t groups, Prefetch& prefetch) {
  for (int64_t g = 0; g < groups; g++, a += stride, b += stride) {
    load_tile<6>(b);
    stream_tile<4>(a);
    add_product<kTypes, 0, 4, 6>();
    load_tile<7>(b + kTile);
    add_product<kTypes, 1, 4, 7>();
    stream_tile<5>(a + kTile);
    prefetch();
    add_product<kTypes, 2, 5, 6>();
    add_product<kTypes, 3, 5, 7>();
  }
}

GW_TILE void store_accumulators(int32_t* out) {
  store_tile<0>(out, 128);
  store_tile<1>(out + 16, 128);
  store_tile<2>(out + 16 * 32, 128);
  store_tile<3>(out + 16 * 32 + 16, 128);
}

struct Prefetches {
  Prefetcher b;
  RowPrefetcher c;
  Prefetches(const IntBlock& x, int64_t calls)
      : b{x.next_b, x.next_b + x.next_b_lines * 64, (x.next_b_lines + calls - 1) / calls}, c{x.next_c, x.next_c_row, x.next_c ? 32 : 0, (32 + calls - 1) / calls} {}
  GW_TILE void operator()() { b(); c(); }
};

template <ByteTypes kTypes> void block8(const IntBlock& x) {
  Prefetches prefetch(x, x.groups);
  zero_accumulators();
  add_groups<kTypes>(static_cast<const char*>(x.a), static_cast<const char*>(x.b), 2 * kTile, x.groups, prefetch);
  store_accumulators(x.out);
}

// ---- 32-bit numbers ------------------------------------------------------------------------------------------------------------

void pack_a32(const IntPanel& p) {
  const auto* const src = static_cast<const uint32_t*>(p.src);
  auto* const dst = static_cast<uint8_t*>(p.dst);
  for (int64_t k = 0; k < p.steps; k += kIntGroup) {
    for (int64_t l = 0; l < 32; l++) {
      const uint32_t* const from = src + l * p.lane + k * p.step;
      __m512i x[4];
      for (int q = 0; q < 4; q++) {
        const int64_t left = l < p.lanes ? p.steps - k - 16 * q : 0;
        if (p.step == 1) {
          x[q] = _mm512_maskz_loadu_epi32(first16(left), from + 16 * q);
        } else {
          alignas(64) uint32_t words[16];
          for (int s = 0; s < 16; s++) words[s] = s < left ? from[(16 * q + s) * p.step] : 0;
          x[q] = _mm512_load_si512(words);
        }
      }
      for (int byte = 0; byte < 4; byte++) {
        const auto pick = [&](int q) { return _mm512_cvtepi32_epi8(_mm512_srli_epi32(x[q], unsigned(8 * byte))); };
        const __m512i row = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_set_m128i(pick(1), pick(0))), _mm256_set_m128i(pick(3), pick(2)), 1);
        _mm512_store_si512(dst + k / kIntGroup * kWordGroup + byte * 2 * kTile + l * 64, row);
      }
    }
  }
}

void pack_b32(const IntPanel& p) {
  const auto* const src = static_cast<const uint32_t*>(p.src);
  auto* const dst = static_cast<uint8_t*>(p.dst);
  const int64_t rounded = (p.steps + kIntGroup - 1) / kIntGroup * kIntGroup;
  for (int64_t k = 0; k < rounded; k += 4) {
    for (int half = 0; half < 2; half++) {
      const __mmask16 lanes = first16(p.lanes - 16 * half);
      __m512i x[4];
      for (int s = 0; s < 4; s++) {
        const uint32_t* const from = src + (k + s) * p.step + 16 * half * p.lane;
        if (k + s >= p.steps) {
          x[s] = _mm512_setzero_si512();
        } else if (p.lane == 1) {
          x[s] = _mm512_maskz_loadu_epi32(lanes, from);
        } else {
          alignas(64) uint32_t words[16];
          for (int l = 0; l < 16; l++) words[l] = lanes >> l & 1 ? from[l * p.lane] : 0;
          x[s] = _mm512_load_si512(words);
        }
      }
      for (int byte = 0; byte < 4; byte++) {
        const auto pick = [&](int s) { return _mm512_cvtepi32_epi8(_mm512_srli_epi32(x[s], unsigned(8 * byte))); };
        _mm512_store_si512(dst + k / kIntGroup * kWordGroup + byte * 2 * kTile + half * kTile + k % kIntGroup / 4 * 64, four_steps(pick(0), pick(1), pick(2), pick(3)));
      }
    }
  }
}

void block32(const IntBlock& x) {
  const char *a = static_cast<const char*>(x.a), *b = static_cast<const char*>(x.b);
  Prefetches prefetch(x, 10 * x.groups);
  alignas(64) int32_t part[32 * 32];
  // Horner's rule over the shifts i + j = 3, 2, 1, 0. The sums wrap, which is right: only their low bits count.
  for (int shift = 3; shift >= 0; shift--) {
    zero_accumulators();
    for (int i = 0; i <= shift; i++) add_groups<kU8U8>(a + i * 2 * kTile, b + (shift - i) * 2 * kTile, kWordGroup, x.groups, prefetch);
    if (shift == 3) { store_accumulators(x.out); continue; }
    store_accumulators(part);
    for (int n = 0; n < 32 * 32; n += 16) {
      _mm512_store_si512(x.out + n, _mm512_add_epi32(_mm512_slli_epi32(_mm512_load_si512(x.out + n), 8), _mm512_load_si512(part + n)));
    }
  }
}

}  // namespace

namespace gw::dense {
constinit const IntKernels kIntAmx = {
    2 * kTile, {pack_a8, pack_a8}, {pack_b8, pack_b8}, {block8<kS8S8>, block8<kU8U8>, block8<kU8S8>}, pack_a32, pack_b32, block32, nullptr};
}
