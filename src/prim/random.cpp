// random.cpp - Philox4x32-10: word w of the stream is word w % 4 of the block with counter w / 4, so any part can be computed on its own.
#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kGroup = 64, kPiece = 4096;  // words per call of the kernel, words per step: fits the L1 cache

// Words [first, first + n).
void words(const Philox& g, uint64_t first, uint32_t* out, size_t n) {
  const auto philox = kernels().philox_bits;
  alignas(kCacheLine) uint32_t part[kGroup];
  uint64_t block = first / 4;
  if (const size_t skip = first % 4) {
    philox(g.key, g.counter_hi, block, 1, part);
    const size_t count = std::min(n, kGroup - skip);
    std::memcpy(out, part + skip, count * sizeof(uint32_t));
    out += count, n -= count, block += kGroup / 4;
  }
  const size_t groups = n / kGroup;
  philox(g.key, g.counter_hi, block, groups, out);
  if (const size_t rest = n % kGroup) {
    philox(g.key, g.counter_hi, block + groups * (kGroup / 4), 1, part);
    std::memcpy(out + groups * kGroup, part, rest * sizeof(uint32_t));
  }
}

// f(words, out, count) turns words into numbers, for pieces of the output. The words of a piece go through a buffer on the stack.
template <class F> gwResult generate(const Ctx& c, const Philox& g, uint64_t first_word, float* out, size_t n, double ns, F&& f) {
  if (n && !out) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  constexpr size_t kBlock = 16 * kPiece;
  run.blocks(div_ceil(n, kBlock), double(kBlock) * ns, [&](size_t b, uint32_t) {
    alignas(kCacheLine) uint32_t piece[kPiece];
    const size_t end = std::min(n, (b + 1) * kBlock);
    for (size_t i = b * kBlock; i < end; i += kPiece) {
      const size_t count = std::min(kPiece, end - i);
      words(g, first_word + i, piece, (count + 1) & ~size_t(1));     // whole pairs
      f(piece, out + i, count);
    }
  });
  return run.result();
}

}  // namespace

gwResult rng_bits(const Ctx& c, Philox g, uint64_t first_word, uint32_t* out, size_t n) {
  if (n && !out) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  constexpr size_t kBlock = 65536;
  run.blocks(div_ceil(n, kBlock), kBlock * 0.6, [&](size_t b, uint32_t) { words(g, first_word + b * kBlock, out + b * kBlock, std::min(kBlock, n - b * kBlock)); });
  return run.result();
}

gwResult rng_uniform(const Ctx& c, Philox g, uint64_t first_word, float* out, size_t n) {
  return generate(c, g, first_word, out, n, 0.7, [](const uint32_t* w, float* y, size_t count) { kernels().uniform(w, y, count); });
}

gwResult rng_normal(const Ctx& c, Philox g, uint64_t first_word, float* out, size_t n) {
  if (first_word % 2) return GW_ERROR_INVALID_VALUE;
  return generate(c, g, first_word, out, n, 1.5, [](const uint32_t* w, float* y, size_t count) {
    kernels().normal(w, y, count / 2);
    if (count % 2) {
      float pair[2];
      kernels().normal(w + count - 1, pair, 1);
      y[count - 1] = pair[0];
    }
  });
}

}  // namespace gw::prim
