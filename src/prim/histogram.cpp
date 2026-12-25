// histogram.cpp - counting into private tables, which are added at the end.
//
// Consecutive equal keys would make every increment wait for the previous one (store forwarding). So element i counts in table i mod 4.
#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kBlock = 65536;
constexpr uint32_t kTables = 4, kMaxInterleavedBins = 4096;  // beyond, conflicts are rare and four tables would leave the L1 cache

// Private counters of one slot: `bins` + 1 counters per table, the last for elements that are dropped.
struct Counters {
  uint32_t bins, tables;
  static uint32_t tables_for(uint32_t bins) { return bins <= kMaxInterleavedBins ? kTables : 1; }
  size_t size() const { return (size_t(bins) + 1) * tables; }
};

void count(const Counters& c, const uint32_t* bin, size_t n, uint32_t* counters) {
  const uint32_t bins = c.bins;
  auto limit = [&](uint32_t b) { return b < bins ? b : bins; };
  size_t i = 0;
  if (c.tables == kTables) {
    uint32_t *t0 = counters, *t1 = t0 + bins + 1, *t2 = t1 + bins + 1, *t3 = t2 + bins + 1;
    for (; i + 4 <= n; i += 4) {
      t0[limit(bin[i])]++;
      t1[limit(bin[i + 1])]++;
      t2[limit(bin[i + 2])]++;
      t3[limit(bin[i + 3])]++;
    }
  }
  for (; i < n; i++) counters[limit(bin[i])]++;
}

// Runs count_block(b, begin, count, counters of the slot) for all blocks and adds the counters to out.
template <class F> gwResult count_blocks(const Ctx& c, size_t n, uint32_t bins, uint32_t* out, F&& count_block) {
  Run run(c);
  const Counters layout{bins, Counters::tables_for(bins)};
  const uint32_t slots = run.slots();
  Scratch scratch(c);
  uint32_t* counters = scratch.take<uint32_t>(slots * layout.size());
  if (!counters) return GW_ERROR_INVALID_VALUE;
  std::memset(counters, 0, slots * layout.size() * sizeof(uint32_t));
  run.blocks(div_ceil(n, kBlock), kBlock * 0.4, [&](size_t b, uint32_t slot) {
    const size_t begin = b * kBlock;
    count_block(begin, std::min(kBlock, n - begin), layout, counters + run.index_of(slot) * layout.size());
  });
  if (run.result() != GW_OK) return run.result();
  constexpr uint32_t kBinsPerBlock = 4096;
  run.blocks(div_ceil(bins, kBinsPerBlock), kBinsPerBlock * 0.2 * slots, [&](size_t b, uint32_t) {
    const uint32_t begin = uint32_t(b) * kBinsPerBlock, end = std::min(bins, begin + kBinsPerBlock);
    for (uint32_t t = 0; t < slots * layout.tables; t++) {
      const uint32_t* from = counters + size_t(t) * (bins + 1);
      for (uint32_t i = begin; i < end; i++) out[i] += from[i];
    }
  });
  return run.result();
}

}  // namespace

size_t histogram_scratch(uint32_t bins) {
  return scratch_for<uint32_t>(rt::num_slots() * Counters{bins, Counters::tables_for(bins)}.size());
}

gwResult histogram_u8(const Ctx& c, const uint8_t* in, size_t n, uint32_t out[256]) {
  if (!out || (n && !in)) return GW_ERROR_INVALID_VALUE;
  std::memset(out, 0, 256 * sizeof(uint32_t));
  return count_blocks(c, n, 256, out, [&](size_t begin, size_t count, const Counters&, uint32_t* counters) {
    uint32_t *t0 = counters, *t1 = t0 + 257, *t2 = t1 + 257, *t3 = t2 + 257;
    const uint8_t* p = in + begin;
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
      uint64_t w;
      std::memcpy(&w, p + i, 8);
      t0[w & 255]++, t1[w >> 8 & 255]++, t2[w >> 16 & 255]++, t3[w >> 24 & 255]++;
      t0[w >> 32 & 255]++, t1[w >> 40 & 255]++, t2[w >> 48 & 255]++, t3[w >> 56]++;
    }
    for (; i < count; i++) t0[p[i]]++;
  });
}

template <class T> gwResult histogram_even(const Ctx& c, const T* in, size_t n, T lo, T hi, uint32_t bins, uint32_t* out) {
  if (!out || bins == 0 || (n && !in) || !(lo < hi)) return GW_ERROR_INVALID_VALUE;
  std::memset(out, 0, size_t(bins) * sizeof(uint32_t));
  const auto even_bins = kernels().of<T>().even_bins;
  return count_blocks(c, n, bins, out, [&](size_t begin, size_t n_block, const Counters& layout, uint32_t* counters) {
    constexpr size_t kPiece = 1024;
    uint32_t bin[kPiece];
    for (size_t i = 0; i < n_block; i += kPiece) {
      const size_t m = std::min(kPiece, n_block - i);
      even_bins(in + begin + i, m, lo, hi, bins, bin);
      count(layout, bin, m, counters);
    }
  });
}

gwResult histogram_index(const Ctx& c, const uint32_t* bin, size_t n, uint32_t bins, uint32_t* out) {
  if ((bins && !out) || (n && !bin)) return GW_ERROR_INVALID_VALUE;
  if (bins == 0) return GW_OK;
  return count_blocks(c, n, bins, out, [&](size_t begin, size_t n_block, const Counters& layout, uint32_t* counters) { count(layout, bin + begin, n_block, counters); });
}

#define GW_INSTANTIATE(T) template gwResult histogram_even(const Ctx&, const T*, size_t, T, T, uint32_t, uint32_t*);
GW_INSTANTIATE(int32_t) GW_INSTANTIATE(uint32_t) GW_INSTANTIATE(int64_t) GW_INSTANTIATE(uint64_t) GW_INSTANTIATE(float) GW_INSTANTIATE(double)

}  // namespace gw::prim
