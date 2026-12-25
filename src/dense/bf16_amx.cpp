// bf16_amx.cpp - the bf16 kernels with AMX.
#include <immintrin.h>

#include "dense/bf16.h"

namespace {
inline __m256i round_to_bf16(__m512 x) {
  __m256i rounded = reinterpret_cast<__m256i>(_mm512_cvtneps_pbh(x));
  __asm__("" : "+x"(rounded));             // no instruction. LLVM 18 joins two of these into one vector of 32 bf16, for which it has no pattern: "Cannot select"
  return rounded;
}
}  // namespace
#include "dense/bf16_split512.h"
#include "dense/tiles.h"

namespace {

template <int kTo, int kA, int kB> GW_TILE void add_product() { _tile_dpbf16ps(kTo, kA, kB); }

// The four products of the A tiles 4, 5 and the B tiles 6, 7 in the accumulators.
GW_TILE void add_all() { add_product<0, 4, 6>(); add_product<1, 4, 7>(); add_product<2, 5, 6>(); add_product<3, 5, 7>(); }

// The last products, each followed by the store of its accumulator while the next one is still at work.
GW_TILE void add_all_and_store(float* out) {
  add_product<0, 4, 6>(); store_tile<0>(out, 128);
  add_product<1, 4, 7>(); store_tile<1>(out + 16, 128);
  add_product<2, 5, 6>(); store_tile<2>(out + 16 * 32, 128);
  add_product<3, 5, 7>(); store_tile<3>(out + 16 * 32 + 16, 128);
}

struct Prefetches {
  Prefetcher b;
  RowPrefetcher c;
  Prefetches(const Bf16Block& x, int64_t calls)
      : b{x.next_b, x.next_b + x.next_b_lines * 64, (x.next_b_lines + calls - 1) / calls}, c{x.next_c, x.next_c_row, x.next_c ? 32 : 0, (32 + calls - 1) / calls} {}
  GW_TILE void operator()() { b(); c(); }
};

void one_part(const Bf16Block& x) {
  const char *a = static_cast<const char*>(x.a), *b = static_cast<const char*>(x.b);
  Prefetches prefetch(x, x.groups);
  zero_accumulators();
  for (int64_t g = 0;; g++, a += kTiles, b += kTiles) {
    load_tile<6>(b);
    stream_tile<4>(a);
    load_tile<7>(b + 1024);
    stream_tile<5>(a + 1024);
    prefetch();
    if (g + 1 >= x.groups) break;
    add_all();
  }
  add_all_and_store(x.out);
}

void two_parts(const Bf16Block& x) {              // order: kTwoParts
  const char *a = static_cast<const char*>(x.a), *b = static_cast<const char*>(x.b);
  Prefetches prefetch(x, 2 * x.groups);
  zero_accumulators();
  for (int64_t g = 0;; g++, a += 2 * kTiles, b += 2 * kTiles) {
    stream_tile<6>(b);
    stream_tile<4>(a + kTiles);
    stream_tile<7>(b + 1024);
    stream_tile<5>(a + kTiles + 1024);
    prefetch();
    add_all();
    stream_tile<4>(a);
    stream_tile<5>(a + 1024);
    prefetch();
    add_all();
    stream_tile<6>(b + kTiles);
    stream_tile<7>(b + kTiles + 1024);
    if (g + 1 >= x.groups) break;
    add_all();
  }
  add_all_and_store(x.out);
}

// First the five small products of all groups, along a path that replaces only one factor at a time, then the large ones. Only `groups` additions happen at the
// magnitude of the result, so its rounding error is below that of one fp32 chain.
void three_parts(const Bf16Block& x) {
  const char *a = static_cast<const char*>(x.a), *b = static_cast<const char*>(x.b);
  Prefetches prefetch(x, 5 * x.groups);
  zero_accumulators();
  const auto load_a = [&](int64_t g, int part) __attribute__((always_inline)) {
    const char* const p = a + (3 * g + part) * kTiles;
    stream_tile<4>(p);
    stream_tile<5>(p + 1024);
  };
  const auto load_b = [&](int64_t g, int part) __attribute__((always_inline)) {
    const char* const p = b + (3 * g + part) * kTiles;
    stream_tile<6>(p);
    stream_tile<7>(p + 1024);
  };
  for (int64_t g = 0; g < x.groups; g++) {
    load_b(g, 0); load_a(g, 2); add_all(); prefetch();
    load_a(g, 1); add_all(); prefetch();
    load_b(g, 1); add_all(); prefetch();
    load_a(g, 0); add_all(); prefetch();
    load_b(g, 2); add_all(); prefetch();
  }
  for (int64_t g = 0;; g++) {
    load_b(g, 0);
    load_a(g, 0);
    if (g + 1 >= x.groups) break;
    add_all();
  }
  add_all_and_store(x.out);
}

}  // namespace

namespace gw::dense {
constinit const Bf16Kernels kBf16Amx = {split_a, split_b, {one_part, two_parts, three_parts}};
}
