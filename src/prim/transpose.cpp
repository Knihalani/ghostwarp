// transpose.cpp - out-of-place transposition in square tiles.
#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {

template <class T> gwResult transpose(const Ctx& c, const T* in, size_t ld_in, T* out, size_t ld_out, size_t rows, size_t cols) {
  if (rows == 0 || cols == 0) return GW_OK;
  if (!in || !out || ld_in < cols || ld_out < rows) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  using Word = std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>;
  constexpr size_t kTile = 64;  // 16 KB of 4-byte elements on each side
  auto tile = [&](size_t r, size_t col) {
    const size_t h = std::min(kTile, rows - r), w = std::min(kTile, cols - col);
    const auto* from = reinterpret_cast<const Word*>(in + r * ld_in + col);
    auto* to = reinterpret_cast<Word*>(out + col * ld_out + r);
    if constexpr (sizeof(T) == 8) kernels().transpose64(from, ld_in, to, ld_out, h, w);
    else kernels().transpose32(from, ld_in, to, ld_out, h, w);
  };
  // Slots share the rows of the output, so that every page of it is written by one of them.
  run.blocks(div_ceil(cols, kTile), double(kTile) * double(rows) * 0.4, [&](size_t b, uint32_t) {
    for (size_t r = 0; r < rows; r += kTile) tile(r, b * kTile);
  });
  return run.result();
}

#define GW_INSTANTIATE(T) template gwResult transpose(const Ctx&, const T*, size_t, T*, size_t, size_t, size_t);
GW_INSTANTIATE(int32_t) GW_INSTANTIATE(uint32_t) GW_INSTANTIATE(int64_t) GW_INSTANTIATE(uint64_t) GW_INSTANTIATE(float) GW_INSTANTIATE(double)

}  // namespace gw::prim
