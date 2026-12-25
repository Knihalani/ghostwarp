// sparse.cpp - sparse matrix times vector, for CSR and SELL-16-sigma.
//
// SELL: 16 rows form a chunk whose entries are stored column by column, padded to the longest row, so that one vector instruction handles 16 rows. Rows are sorted
// by length inside windows of sigma rows to keep the padding small. Layout of the converted matrix in one piece of memory: chunk_off, perm, col, val.
#include <numeric>
#include <vector>

#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr int64_t kChunk = 16;
constexpr double kNsPerEntry = 0.5;
int64_t chunks_of(int64_t rows) { return (rows + kChunk - 1) / kChunk; }

bool is_valid(const CsrView& a) { return a.rows >= 0 && a.cols >= 0 && a.cols <= INT32_MAX && (a.rows == 0 || a.rowptr) && (a.rows == 0 || a.rowptr[a.rows] == a.rowptr[0] || (a.col && a.val)); }

uint32_t window_of(uint32_t sigma) { return std::max<uint32_t>(kChunk, (sigma + kChunk - 1) / kChunk * kChunk); }

// Rows [first, first + count), longest first, equal lengths in their old order.
void sort_window(const CsrView& a, int64_t first, uint32_t count, int32_t* rows) {
  std::iota(rows, rows + count, int32_t(first));
  auto length = [&](int32_t r) { return a.rowptr[r + 1] - a.rowptr[r]; };
  std::sort(rows, rows + count, [&](int32_t p, int32_t q) { return length(p) != length(q) ? length(p) > length(q) : p < q; });
}

}  // namespace

// An upper bound found in one pass, without sorting: a chunk is no longer than the longest rows of its window allow.
size_t sell_bytes(const CsrView& a, uint32_t sigma) {
  if (!is_valid(a)) return 0;
  const uint32_t window = window_of(sigma);
  size_t entries = 0;
  std::vector<int32_t> rows(window);
  for (int64_t first = 0; first < a.rows; first += window) {
    const uint32_t count = uint32_t(std::min<int64_t>(window, a.rows - first));
    sort_window(a, first, count, rows.data());
    for (uint32_t i = 0; i < count; i += kChunk) entries += size_t(a.rowptr[rows[i] + 1] - a.rowptr[rows[i]]) * kChunk;
  }
  const size_t chunks = size_t(chunks_of(a.rows));
  return scratch_for<int64_t>(chunks + 1) + scratch_for<int32_t>(chunks * kChunk) + scratch_for<int32_t>(entries) + scratch_for<float>(entries);
}

gwResult csr_to_sell(const Ctx& c, const CsrView& a, uint32_t sigma, void* mem, size_t mem_bytes, SellView* out) {
  if (!is_valid(a) || !mem || !out) return GW_ERROR_INVALID_VALUE;
  const uint32_t window = window_of(sigma);
  const size_t chunks = size_t(chunks_of(a.rows));
  Scratch memory(Ctx{mem, mem_bytes, 0});
  int64_t* offsets = memory.take<int64_t>(chunks + 1);
  int32_t* perm = memory.take<int32_t>(chunks * kChunk);
  if (!offsets || !perm) return GW_ERROR_INVALID_VALUE;

  Run run(c);
  run.blocks(div_ceil(size_t(a.rows), window), window * 20.0, [&](size_t w, uint32_t) {
    const int64_t first = int64_t(w) * window;
    const uint32_t count = uint32_t(std::min<int64_t>(window, a.rows - first));
    sort_window(a, first, count, perm + first);
    for (uint32_t i = 0; i < count; i += kChunk) offsets[(first + i) / kChunk + 1] = (a.rowptr[perm[first + i] + 1] - a.rowptr[perm[first + i]]) * kChunk;
  });
  if (run.result() != GW_OK) return run.result();
  for (size_t r = size_t(a.rows); r < chunks * kChunk; r++) perm[r] = -1;
  offsets[0] = 0;
  for (size_t i = 0; i < chunks; i++) offsets[i + 1] += offsets[i];

  int32_t* col = memory.take<int32_t>(size_t(offsets[chunks]));
  float* val = memory.take<float>(size_t(offsets[chunks]));
  if (!col || !val) return GW_ERROR_INVALID_VALUE;
  const double ns_per_chunk = chunks ? double(offsets[chunks]) / double(chunks) * 2 : 0;
  run.blocks(chunks, ns_per_chunk, [&](size_t chunk, uint32_t) {
    const int64_t begin = offsets[chunk], width = (offsets[chunk + 1] - begin) / kChunk;
    for (int l = 0; l < kChunk; l++) {
      const int32_t row = perm[int64_t(chunk) * kChunk + l];
      const int32_t from = row < 0 ? 0 : a.rowptr[row], length = row < 0 ? 0 : a.rowptr[row + 1] - from;
      for (int64_t j = 0; j < width; j++) {
        const bool present = j < length;
        col[begin + j * kChunk + l] = present ? a.col[from + j] : -1;
        val[begin + j * kChunk + l] = present ? a.val[from + j] : 0.0f;
      }
    }
  });
  if (run.result() == GW_OK) *out = {a.rows, offsets, col, perm, val};
  return run.result();
}

namespace {
// First index i in [0, count] with offsets[i] >= target. offsets ascends.
template <class I> int64_t first_reaching(const I* offsets, int64_t count, int64_t target) { return std::lower_bound(offsets, offsets + count + 1, target) - offsets; }

// Runs f(begin, end) for ranges of rows with about the same number of entries.
template <class I, class F> gwResult by_entries(const Ctx& c, const I* offsets, int64_t rows, F&& f) {
  Run run(c);
  const int64_t base = offsets[0], work = offsets[rows] - base + 4 * rows;  // a row costs as much as four entries
  const size_t parts = run.slots() == 1 ? 1 : std::min<size_t>(size_t(run.slots()) * 8, size_t(work / 8192 + 1));
  auto boundary = [&](size_t p) -> int64_t {  // smallest r with offsets[r] - base + 4 r >= p / parts of the work
    const int64_t target = int64_t(double(work) * double(p) / double(parts));
    int64_t low = 0, high = rows;
    while (low < high) {
      const int64_t middle = (low + high) / 2;
      if (offsets[middle] - base + 4 * middle >= target) high = middle;
      else low = middle + 1;
    }
    return low;
  };
  run.blocks(parts, double(work) / double(parts) * kNsPerEntry, [&](size_t p, uint32_t) { f(p == 0 ? 0 : boundary(p), p + 1 == parts ? rows : boundary(p + 1)); });
  return run.result();
}
}  // namespace

gwResult spmv(const Ctx& c, const CsrView& a, const float* x, float* y, float alpha, float beta) {
  if (!is_valid(a) || (a.rows && !y) || (a.rows && a.rowptr[a.rows] != a.rowptr[0] && !x)) return GW_ERROR_INVALID_VALUE;
  if (a.rows == 0) return GW_OK;
  return by_entries(c, a.rowptr, a.rows, [&](int64_t begin, int64_t end) { kernels().spmv_csr(a, begin, end, x, y, alpha, beta); });
}
gwResult spmv(const Ctx& c, const SellView& a, const float* x, float* y, float alpha, float beta) {
  if (a.rows < 0 || (a.rows && (!a.chunk_off || !a.perm || !y))) return GW_ERROR_INVALID_VALUE;
  if (a.rows == 0) return GW_OK;
  return by_entries(c, a.chunk_off, chunks_of(a.rows), [&](int64_t begin, int64_t end) { kernels().spmv_sell(a, begin, end, x, y, alpha, beta); });
}

}  // namespace gw::prim
