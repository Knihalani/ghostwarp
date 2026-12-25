// tiles.h - AMX tiles for the *_amx.cpp files, which alone may include it. Everything has internal linkage.
//
// All kernels of the library use one configuration, eight tiles of 16 rows x 64 bytes: loading a configuration costs some 200 cycles.
//   tiles 0..3: accumulators of a 32 x 32 block, [row half * 2 + column half]    tiles 4, 5: panels of A    tiles 6, 7: panels of B
#pragma once
#include <immintrin.h>
#include <stdint.h>

namespace {
#define GW_TILE inline __attribute__((always_inline))

template <int kTile> GW_TILE void zero_tile() { _tile_zero(kTile); }
template <int kTile> GW_TILE void load_tile(const void* p, int64_t row = 64) { _tile_loadd(kTile, p, row); }
// For data that is read once from L2: does not displace what is in L1.
template <int kTile> GW_TILE void stream_tile(const void* p, int64_t row = 64) { _tile_stream_loadd(kTile, p, row); }
template <int kTile> GW_TILE void store_tile(void* p, int64_t row) { _tile_stored(kTile, p, row); }

GW_TILE void zero_accumulators() { zero_tile<0>(); zero_tile<1>(); zero_tile<2>(); zero_tile<3>(); }

// Brings memory into L2, spread evenly over the tile instructions of a kernel, which leave the load ports idle.
struct Prefetcher {
  const char* line; const char* end;
  int64_t per_call;                          // lines
  GW_TILE void operator()() {
    for (int64_t n = 0; n < per_call && line < end; n++, line += 64) _mm_prefetch(line, _MM_HINT_T1);
  }
};
struct RowPrefetcher {                       // 32 rows of 128 bytes
  const char* row; int64_t stride;
  int64_t left, per_call;
  GW_TILE void operator()() {
    for (int64_t n = 0; n < per_call && left > 0; n++, left--, row += stride) {
      _mm_prefetch(row, _MM_HINT_T1);
      _mm_prefetch(row + 64, _MM_HINT_T1);
      _mm_prefetch(row + 127, _MM_HINT_T1);
    }
  }
};
}  // namespace
