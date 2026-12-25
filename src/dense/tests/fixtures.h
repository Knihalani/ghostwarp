// fixtures.h - operands for the tests of dense: buffers that end at an unmapped page, random numbers, the scalar loop.
#pragma once
#include <sys/mman.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "ghostwarp/dense.h"
#include "runtime/arena.h"

namespace gw::dense::test {

// n elements whose last byte is followed by an unmapped page. `at_start`: whose first byte is preceded by one.
template <class T> class Guarded {
 public:
  explicit Guarded(int64_t n, bool at_start = false) {
    constexpr size_t kPage = 4096;
    const size_t bytes = size_t(n) * sizeof(T), body = (bytes + kPage - 1) / kPage * kPage;
    size_ = body + 2 * kPage;
    map_ = static_cast<char*>(mmap(nullptr, size_, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    if (body) mprotect(map_ + kPage, body, PROT_READ | PROT_WRITE);
    data_ = reinterpret_cast<T*>(map_ + kPage + (at_start ? 0 : body - bytes));
  }
  Guarded(Guarded&& o) noexcept : map_(o.map_), size_(o.size_), data_(o.data_) { o.map_ = nullptr; }
  Guarded(const Guarded&) = delete;
  ~Guarded() { if (map_) munmap(map_, size_); }
  T* data() { return data_; }
  const T* data() const { return data_; }
  T& operator[](int64_t i) { return data_[i]; }
  const T& operator[](int64_t i) const { return data_[i]; }

 private:
  char* map_;
  size_t size_;
  T* data_;
};

// A rows x cols matrix in memory of its own. Elements outside of it (between rows) have a pattern that intact() verifies.
enum class Order { Rows, Columns, RowsReversed, Strided };
template <class T> class Matrix {
 public:
  Matrix(int64_t rows, int64_t cols, Order order = Order::Rows, int64_t gap = 0) : rows_(rows), cols_(cols), memory_(extent(rows, cols, order, gap), order == Order::RowsReversed) {
    const int64_t n = extent(rows, cols, order, gap);
    memset(static_cast<void*>(memory_.data()), 0x5b, size_t(n) * sizeof(T));
    first_ = memory_.data();
    switch (order) {
      case Order::Rows: rs = cols + gap; cs = 1; break;
      case Order::Columns: rs = 1; cs = rows + gap; break;
      case Order::RowsReversed: rs = -(cols + gap); cs = 1; first_ += (rows ? rows - 1 : 0) * (cols + gap); break;
      case Order::Strided: cs = 3; rs = 3 * cols + gap; break;
    }
    size_ = n;
  }
  T& operator()(int64_t i, int64_t j) { return first_[i * rs + j * cs]; }
  const T& operator()(int64_t i, int64_t j) const { return first_[i * rs + j * cs]; }
  T* data() { return first_; }
  int64_t rows() const { return rows_; }
  int64_t cols() const { return cols_; }
  template <class F> void fill(F f) { for (int64_t i = 0; i < rows_; i++) for (int64_t j = 0; j < cols_; j++) (*this)(i, j) = T(f()); }
  // Bytes that are not elements still have the pattern.
  bool intact() const {
    std::vector<bool> used(size_t(size_), false);
    for (int64_t i = 0; i < rows_; i++) for (int64_t j = 0; j < cols_; j++) used[size_t(&(*this)(i, j) - memory_.data())] = true;
    for (int64_t n = 0; n < size_; n++) {
      if (used[size_t(n)]) continue;
      for (size_t b = 0; b < sizeof(T); b++) if (reinterpret_cast<const uint8_t*>(memory_.data() + n)[b] != 0x5b) return false;
    }
    return true;
  }
  SrcSum source() { return src(first_, rs, cs); }
  DstSum target() { return dst(first_, rs, cs); }
  int64_t rs = 0, cs = 0;

 private:
  static int64_t extent(int64_t rows, int64_t cols, Order order, int64_t gap) {
    if (!rows || !cols) return 0;
    switch (order) {
      case Order::Columns: return (cols - 1) * (rows + gap) + rows;
      case Order::Strided: return (rows - 1) * (3 * cols + gap) + 3 * (cols - 1) + 1;
      default: return (rows - 1) * (cols + gap) + cols;
    }
  }
  int64_t rows_, cols_, size_ = 0;
  Guarded<T> memory_;
  T* first_;
};

using Random = std::mt19937_64;
// Log-normal magnitudes times a random sign: the entries differ by orders of magnitude, so that every change of order or rounding shows.
struct Rough {
  explicit Rough(Random& r, double s = 2) : random(r), sigma(s) {}
  double operator()() { return std::exp(normal(random) * sigma) * (random() & 1 ? 1 : -1); }
  Random& random;
  double sigma;
  std::normal_distribution<double> normal{0, 1};
};

template <class T> bool same_bits(T a, T b) { return memcmp(&a, &b, sizeof(T)) == 0 || (a != a && b != b); }

// Calls gemm with a workspace of exactly the promised size.
inline Status multiply(const GemmDesc& d, Report* report = nullptr) {
  const size_t bytes = gemm_workspace(d);
  std::unique_ptr<char, decltype(&free)> workspace(static_cast<char*>(aligned_alloc(64, (bytes + 127) / 64 * 64)), free);
  return gemm(d, workspace.get(), bytes, report);
}

struct Packed {
  std::vector<char> storage;
  PackedMatrix m;
  Status status;
  Packed(bool is_a, int64_t rows, int64_t cols, const SrcSum& x, Dtype t, Contract c = Contract::EXACT) {
    const size_t bytes = packed_bytes(is_a, rows, cols, t, c);
    storage.resize(bytes + 64);
    void* p = storage.data() + (64 - uintptr_t(storage.data()) % 64) % 64;
    status = pack(&m, p, bytes, is_a, rows, cols, x, t, c);
  }
};

// One step of the exact contract.
template <class T> T step(T c, T a, T b, Rounding r) { return r == Rounding::FMA ? std::fma(a, b, c) : c + a * b; }

}  // namespace gw::dense::test
