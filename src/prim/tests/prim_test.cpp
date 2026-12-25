// prim_test.cpp - every primitive against a plain sequential reference, at awkward sizes, with operands that end at an unmapped page, called from two host threads and from
// inside a region.
#include <sys/mman.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <random>
#include <thread>
#include <vector>

#include "base/cpu.h"
#include "ghostwarp/prim.h"
#include "prim/kernels.h"
#include "runtime/pool.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::prim;

namespace {

// n elements directly in front of an unmapped page, and behind one if the size is a multiple of the page size: reading or writing outside is a crash.
template <class T> class Guarded {
 public:
  explicit Guarded(size_t n) : n_(n) {
    const size_t page = 4096, bytes = (n * sizeof(T) + page - 1) / page * page;
    total_ = bytes + 2 * page;
    base_ = static_cast<char*>(mmap(nullptr, total_, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (bytes) mprotect(base_ + page, bytes, PROT_READ | PROT_WRITE);
    data_ = reinterpret_cast<T*>(base_ + page + bytes) - n;
  }
  Guarded(const std::vector<T>& v) : Guarded(v.size()) { std::copy(v.begin(), v.end(), data_); }
  ~Guarded() { munmap(base_, total_); }
  Guarded(const Guarded&) = delete;
  T* data() { return data_; }
  T& operator[](size_t i) { return data_[i]; }
  std::vector<T> vector() const { return {data_, data_ + n_}; }

 private:
  size_t n_, total_;
  char* base_;
  T* data_;
};

const std::vector<size_t> kSizes = {0, 1, 2, 3, 7, 8, 15, 16, 17, 31, 63, 64, 65, 100, 1000, 4095, 65535, 65536, 65537, 131072, 200001};

struct Memory {
  std::vector<char> bytes;
  explicit Memory(size_t n) : bytes(n) {}
  Ctx ctx(uint32_t flags = 0) { return {bytes.data(), bytes.size(), flags}; }
};

template <class T> std::vector<T> random_values(size_t n, uint64_t seed) {
  std::mt19937_64 rng(seed);
  std::vector<T> v(n);
  for (T& x : v) {
    if constexpr (std::is_floating_point_v<T>) x = T(std::uniform_real_distribution<double>(-100, 100)(rng));
    else x = T(rng());
  }
  return v;
}

template <class T> T reference_op(T a, T b, Op op) {
  using U = std::conditional_t<sizeof(T) == 8, uint64_t, uint32_t>;
  if constexpr (std::is_floating_point_v<T>) {
    switch (op) {
      case Op::Add: return a + b;
      case Op::Mul: return a * b;
      case Op::Min: return std::fmin(a, b);
      default: return std::fmax(a, b);
    }
  } else {
    switch (op) {
      case Op::Add: return T(U(a) + U(b));
      case Op::Mul: return T(U(a) * U(b));
      case Op::Min: return std::min(a, b);
      case Op::Max: return std::max(a, b);
      case Op::And: return a & b;
      case Op::Or: return a | b;
      default: return a ^ b;
    }
  }
}
constexpr Op kAllOps[] = {Op::Add, Op::Mul, Op::Min, Op::Max, Op::And, Op::Or, Op::Xor};

template <class T> class PrimValues : public ::testing::Test {};
using ValueTypes = ::testing::Types<int32_t, uint32_t, int64_t, uint64_t, float, double>;
TYPED_TEST_SUITE(PrimValues, ValueTypes);

// ---- reduce and scan ----------------------------------------------------------------------------------------------------------------------------------------------

// Values for which every partial result is exact, in any order of evaluation, so that results can be compared bit by bit.
template <class T> std::vector<T> exact_values(size_t n, uint32_t seed, Op op) {
  std::vector<T> v = random_values<T>(n, seed);
  if constexpr (std::is_floating_point_v<T>) {
    if (op == Op::Add) for (T& x : v) x = std::trunc(x);                    // sums of integers below 2^24
    std::mt19937 rng(seed);
    if (op == Op::Mul) {                                                    // signs and 30 factors of 2^+-3: any product lies in [2^-90, 2^90]
      for (T& x : v) x = rng() % 2 ? T(1) : T(-1);
      for (int i = 0; i < 30 && n > 0; i++) v[rng() % n] = std::ldexp(T(1), i % 2 ? 3 : -3);
    }
  }
  return v;
}

TYPED_TEST(PrimValues, ReduceAndScanMatchTheSequentialResult) {
  using T = TypeParam;
  constexpr bool kReal = std::is_floating_point_v<T>;
  for (size_t n : kSizes) {
    for (Op op : kAllOps) {
      if (kReal && op > Op::Max) continue;
      const bool rounds = kReal && (op == Op::Add || op == Op::Mul);
      for (uint32_t flags : {0u, uint32_t(kStrictOrder)}) {
        if (flags && !rounds) continue;
        std::vector<T> values = flags ? random_values<T>(n, n) : exact_values<T>(n, uint32_t(n), op);
        if (flags && op == Op::Mul) for (T& x : values) x = T(1) + x / T(1e7);  // products that stay finite
        std::vector<T> inclusive(n), exclusive(n);
        T sum = T(3);
        for (size_t i = 0; i < n; i++) {
          exclusive[i] = sum;
          inclusive[i] = sum = reference_op(sum, values[i], op);
        }
        Guarded<T> in(values), out(n);
        Memory memory(scan_scratch<T>(n));
        SCOPED_TRACE("n " + std::to_string(n) + ", op " + std::to_string(int(op)) + ", flags " + std::to_string(flags));
        T total;
        ASSERT_EQ(reduce(memory.ctx(flags), in.data(), n, op, T(3), &total), GW_OK);
        ASSERT_EQ(total, sum);
        for (bool is_exclusive : {false, true}) {
          const std::vector<T>& expected = is_exclusive ? exclusive : inclusive;
          ASSERT_EQ(scan(memory.ctx(flags), in.data(), out.data(), n, op, T(3), is_exclusive), GW_OK);
          for (size_t i = 0; i < n; i++) ASSERT_EQ(out[i], expected[i]) << i;
          Guarded<T> in_place(values);
          ASSERT_EQ(scan(memory.ctx(flags), in_place.data(), in_place.data(), n, op, T(3), is_exclusive), GW_OK);
          ASSERT_EQ(in_place.vector(), expected) << "in place";
        }
      }
    }
  }
}

TYPED_TEST(PrimValues, FloatingPointSumsDoNotDependOnTheNumberOfSlotsOrTheInstructionSet) {
  using T = TypeParam;
  const size_t n = 300007;
  const std::vector<T> in = random_values<T>(n, 5);
  std::vector<T> a(n), b(n);
  Memory memory(scan_scratch<T>(n));
  T sum_a, sum_b;
  ASSERT_EQ(reduce(memory.ctx(), in.data(), n, Op::Add, T(0), &sum_a), GW_OK);
  ASSERT_EQ(reduce(memory.ctx(kSerial), in.data(), n, Op::Add, T(0), &sum_b), GW_OK);
  EXPECT_EQ(sum_a, sum_b);
  ASSERT_EQ(scan(memory.ctx(), in.data(), a.data(), n, Op::Add, T(0), false), GW_OK);
  ASSERT_EQ(scan(memory.ctx(kSerial), in.data(), b.data(), n, Op::Add, T(0), false), GW_OK);
  EXPECT_EQ(a, b);
  if (cpu().best < Isa::Avx512Base) return;
  const auto &x = kBaselineKernels.of<T>(), &y = kAvx512Kernels.of<T>();
  for (Op op : {Op::Add, Op::Mul, Op::Min, Op::Max}) {
    for (size_t count : {size_t(1), size_t(77), size_t(5000)}) {
      EXPECT_EQ(x.reduce(in.data(), count, op), y.reduce(in.data(), count, op));
      x.scan(in.data(), a.data(), count, op, T(1), true, false);
      y.scan(in.data(), b.data(), count, op, T(1), true, false);
      EXPECT_EQ(std::memcmp(a.data(), b.data(), count * sizeof(T)), 0);
    }
  }
}

// ---- compress, partition, topk ------------------------------------------------------------------------------------------------------------------------------------------

TYPED_TEST(PrimValues, CompressAndPartitionAreStable) {
  using T = TypeParam;
  std::mt19937 rng(1);
  for (size_t n : kSizes) {
    const std::vector<T> values = random_values<T>(n, n + 1);
    for (int percent : {0, 3, 50, 100}) {
      std::vector<uint8_t> f(n);
      for (uint8_t& x : f) x = int(rng() % 100) < percent ? uint8_t(1 + rng() % 255) : 0;  // any nonzero byte counts
      std::vector<T> kept, rest;
      for (size_t i = 0; i < n; i++) (f[i] ? kept : rest).push_back(values[i]);
      Guarded<T> in(values), out(n), exact(kept.size());
      Guarded<uint8_t> flags(f);
      Memory memory(select_scratch(n));
      size_t count = 99;
      ASSERT_EQ(compress(memory.ctx(), in.data(), flags.data(), exact.data(), n, &count), GW_OK);  // no write behind the last kept element
      ASSERT_EQ(count, kept.size());
      ASSERT_EQ(std::memcmp(exact.data(), kept.data(), count * sizeof(T)), 0) << n;
      ASSERT_EQ(partition(memory.ctx(), in.data(), flags.data(), out.data(), n, &count), GW_OK);
      ASSERT_EQ(count, kept.size());
      kept.insert(kept.end(), rest.begin(), rest.end());
      ASSERT_EQ(out.vector(), kept) << n;
    }
  }
}

TYPED_TEST(PrimValues, TopkOrdersTiesByIndexAndPutsNanLast) {
  using T = TypeParam;
  std::mt19937 rng(2);
  for (size_t n : kSizes) {
    for (int distinct : {1, 5, 1 << 30}) {
      std::vector<T> v(n);
      for (T& x : v) x = T(int(rng() % uint32_t(distinct))) - T(2);
      if constexpr (std::is_floating_point_v<T>) {
        for (size_t i = 0; i < n; i += 5) v[i] = i % 3 ? std::numeric_limits<T>::quiet_NaN() : i % 2 ? T(-0.0) : T(0);
      }
      if (n > 10) v[n / 2] = std::numeric_limits<T>::max(), v[n / 3] = std::numeric_limits<T>::lowest();
      std::vector<uint32_t> order(n);
      std::iota(order.begin(), order.end(), 0u);
      std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return v[b] != v[b] ? v[a] == v[a] : v[a] > v[b]; });
      for (uint32_t k : {1u, 10u, 1000u, uint32_t(n)}) {
        if (k > n || k == 0) continue;
        Guarded<T> in(v), value(k);
        Guarded<uint32_t> index(k);
        Memory memory(topk_scratch(n, k));
        ASSERT_EQ(topk(memory.ctx(), in.data(), n, k, value.data(), index.data()), GW_OK);
        ASSERT_EQ(index.vector(), std::vector<uint32_t>(order.begin(), order.begin() + k)) << n << " " << k;
        for (uint32_t i = 0; i < k; i++) ASSERT_EQ(std::memcmp(&value[i], &v[index[i]], sizeof(T)), 0);
      }
    }
  }
}

// ---- histograms and transposition ------------------------------------------------------------------------------------------------------------------------------------------

TYPED_TEST(PrimValues, HistogramEvenDropsWhatIsOutside) {
  using T = TypeParam;
  std::mt19937_64 rng(3);
  for (size_t n : kSizes) {
    for (uint32_t bins : {1u, 7u, 256u, 5000u}) {
      const T lo = T(10), hi = T(10007);
      std::vector<T> v(n);
      for (T& x : v) x = T(rng() % 11000);
      if (n > 4) v[1] = lo, v[2] = hi, v[3] = std::numeric_limits<T>::max(), v[4] = std::numeric_limits<T>::lowest();
      if constexpr (std::is_floating_point_v<T>) if (n > 5) v[0] = std::numeric_limits<T>::quiet_NaN(), v[5] = std::nextafter(hi, lo);
      std::vector<uint32_t> expected(bins);
      for (T x : v) {
        if (!(x >= lo && x < hi)) continue;
        uint64_t bin;
        if constexpr (std::is_floating_point_v<T>) bin = uint64_t((x - lo) * (T(bins) / (hi - lo)));
        else bin = uint64_t(x - lo) * bins / uint64_t(hi - lo);
        expected[std::min<uint64_t>(bin, bins - 1)]++;
      }
      Guarded<T> in(v);
      Guarded<uint32_t> out(bins);
      Memory memory(histogram_scratch(bins));
      ASSERT_EQ(histogram_even(memory.ctx(), in.data(), n, lo, hi, bins, out.data()), GW_OK);
      ASSERT_EQ(out.vector(), expected) << n << " " << bins;
    }
  }
}

TEST(Prim, HistogramOfBytesAndIndices) {
  std::mt19937_64 rng(4);
  for (size_t n : kSizes) {
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; i++) v[i] = i % 3 ? uint8_t(rng()) : 7;
    Guarded<uint8_t> in(v);
    Guarded<uint32_t> out(256);
    std::vector<uint32_t> expected(256);
    for (uint8_t x : v) expected[x]++;
    Memory memory(histogram_scratch(256));
    ASSERT_EQ(histogram_u8(memory.ctx(), in.data(), n, out.data()), GW_OK);
    ASSERT_EQ(out.vector(), expected);
    for (uint32_t bins : {1u, 100u, 70000u}) {
      std::vector<uint32_t> index(n), sums(bins, 5);
      for (uint32_t& x : index) x = rng() % 8 ? uint32_t(rng() % (bins + 1)) : uint32_t(rng());
      Guarded<uint32_t> bin(index), counts(sums);
      for (uint32_t x : index) if (x < bins) sums[x]++;
      Memory more(histogram_scratch(bins));
      ASSERT_EQ(histogram_index(more.ctx(), bin.data(), n, bins, counts.data()), GW_OK);
      ASSERT_EQ(counts.vector(), sums) << "adds to the old counts";
    }
  }
}

TYPED_TEST(PrimValues, TransposeLeavesTheGapsAlone) {
  using T = TypeParam;
  for (auto [rows, cols] : {std::pair<size_t, size_t>{1, 1}, {1, 100}, {100, 1}, {16, 16}, {17, 33}, {64, 64}, {65, 127}, {300, 200}}) {
    const size_t ld_in = cols + 3, ld_out = rows + 5;
    Guarded<T> in(ld_in * (rows - 1) + cols), out(ld_out * (cols - 1) + rows);
    for (size_t i = 0; i < ld_in * (rows - 1) + cols; i++) in[i] = T(i % 100003);
    for (size_t i = 0; i < ld_out * (cols - 1) + rows; i++) out[i] = T(77);
    ASSERT_EQ(transpose(Ctx{}, in.data(), ld_in, out.data(), ld_out, rows, cols), GW_OK);
    for (size_t i = 0; i < ld_out * (cols - 1) + rows; i++) {
      const size_t c = i / ld_out, r = i % ld_out;
      ASSERT_EQ(out[i], r < rows ? in[r * ld_in + c] : T(77)) << r << " " << c;
    }
  }
}

// ---- sort -------------------------------------------------------------------------------------------------------------------------------------------------------------------

template <class K> uint64_t reference_image(K k, int lo, int hi) {
  uint64_t u = 0;
  std::memcpy(&u, &k, sizeof k);
  const int bits = 8 * sizeof(K);
  if (std::is_floating_point_v<K> && u >> (bits - 1)) u = ~u;
  else if (std::is_signed_v<K>) u ^= uint64_t(1) << (bits - 1);
  u >>= lo;
  return hi - lo == 64 ? u : u & ((uint64_t(1) << (hi - lo)) - 1);
}

enum class Keys { Random, FewValues, SmallRange, Constant, Sorted, Skewed };
template <class K> std::vector<K> make_keys(size_t n, Keys kind) {
  std::mt19937_64 rng(n * 31 + uint64_t(kind));
  std::vector<K> v(n);
  for (size_t i = 0; i < n; i++) {
    const uint64_t r = rng();
    uint64_t bits = r;
    if (kind == Keys::FewValues) bits = (r % 5) * 0x123456789abcdefull;
    if (kind == Keys::SmallRange) bits = r % 1000;
    if (kind == Keys::Constant) bits = 42;
    if (kind == Keys::Sorted) bits = i * 1000;
    if (kind == Keys::Skewed) bits = r % 8 ? r & 0xffff : r;
    std::memcpy(&v[i], &bits, sizeof(K));
  }
  return v;
}

template <class K> class PrimSort : public ::testing::Test {};
using KeyTypes = ::testing::Types<uint8_t, uint16_t, int32_t, uint32_t, int64_t, uint64_t, float, double>;
TYPED_TEST_SUITE(PrimSort, KeyTypes);

template <class K, class V> void check_pairs(size_t n, Keys kind, int lo, int hi, bool descending) {
  const std::vector<K> k = make_keys<K>(n, kind);
  std::vector<uint32_t> order(n);
  std::iota(order.begin(), order.end(), 0u);
  std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
    const uint64_t x = reference_image(k[a], lo, hi), y = reference_image(k[b], lo, hi);
    return descending ? x > y : x < y;
  });
  Guarded<K> keys(k), tmp(n);
  Guarded<V> vals(n), tmp_vals(n);
  for (size_t i = 0; i < n; i++) vals[i] = V(i);
  Memory memory(sort_scratch(n, sizeof(K), sizeof(V)));
  ASSERT_EQ(sort_pairs(memory.ctx(), keys.data(), vals.data(), tmp.data(), tmp_vals.data(), n, lo, hi, descending), GW_OK);
  for (size_t i = 0; i < n; i++) {
    ASSERT_EQ(uint64_t(vals[i]), order[i]) << i << " of " << n << " kind " << int(kind) << " bits " << lo << ".." << hi;
    ASSERT_EQ(std::memcmp(&keys[i], &k[order[i]], sizeof(K)), 0);
  }
  Guarded<K> alone(k);
  ASSERT_EQ(sort_keys(memory.ctx(), alone.data(), tmp.data(), n, lo, hi, descending), GW_OK);
  ASSERT_EQ(std::memcmp(alone.data(), keys.data(), n * sizeof(K)), 0);
}

TYPED_TEST(PrimSort, IsStableForAllBitRangesAndDistributions) {
  using K = TypeParam;
  constexpr int kBits = 8 * sizeof(K);
  for (size_t n : {0, 1, 2, 24, 25, 1000, 65536, 65537, 150001}) {
    for (Keys kind : {Keys::Random, Keys::FewValues, Keys::SmallRange, Keys::Constant, Keys::Sorted, Keys::Skewed}) {
      check_pairs<K, uint32_t>(n, kind, 0, kBits, false);
      check_pairs<K, uint64_t>(n, kind, 0, kBits, true);
      check_pairs<K, uint32_t>(n, kind, 3, kBits - 1, kind == Keys::Random);
      check_pairs<K, uint32_t>(n, kind, 2, 2, false);
    }
  }
}

TEST(Prim, SortOfManyKeys) {  // enough for streaming stores
  const size_t n = (size_t(5) << 20) + 3;
  std::vector<uint32_t> k = make_keys<uint32_t>(n, Keys::Random), expected = k;
  std::sort(expected.begin(), expected.end());
  Guarded<uint32_t> keys(k);
  std::unique_ptr<uint32_t[], decltype(&std::free)> tmp(static_cast<uint32_t*>(std::aligned_alloc(64, (n * 4 + 63) / 64 * 64)), &std::free);
  Memory memory(sort_scratch(n, 4, 0));
  ASSERT_EQ(sort_keys(memory.ctx(), keys.data(), tmp.get(), n, 0, 32, false), GW_OK);
  EXPECT_EQ(std::memcmp(keys.data(), expected.data(), n * 4), 0);
}

// ---- sparse ------------------------------------------------------------------------------------------------------------------------------------------------------------------

TEST(Prim, SpmvCsrAndSell) {
  std::mt19937 rng(6);
  for (int64_t rows : {0, 1, 15, 16, 17, 1000, 20000}) {
    const int64_t cols = rows + 3;
    std::vector<int32_t> rowptr(size_t(rows) + 1), col;
    std::vector<float> val;
    for (int64_t r = 0; r < rows; r++) {
      const int length = r % 7 == 0 ? 0 : r % 501 == 1 ? 100 : int(rng() % 20);
      for (int i = 0; i < length; i++) col.push_back(int32_t(rng() % uint64_t(cols))), val.push_back(float(int(rng() % 2001) - 1000) / 8);
      rowptr[size_t(r) + 1] = int32_t(col.size());
    }
    std::vector<float> x_values(static_cast<size_t>(cols)), y0(static_cast<size_t>(rows));
    for (float& v : x_values) v = float(int(rng() % 2001) - 1000) / 8;
    for (float& v : y0) v = float(int(rng() % 100));
    if (cols > 10) x_values[0] = INFINITY;  // padding must not touch it
    Guarded<float> x(x_values), value(val);
    Guarded<int32_t> column(col), rows_begin(rowptr);
    const CsrView a{rows, cols, rows_begin.data(), column.data(), value.data()};
    for (uint32_t sigma : {1u, 100u, 4096u}) {
      Memory storage(sell_bytes(a, sigma));
      SellView sell;
      ASSERT_EQ(csr_to_sell(Ctx{}, a, sigma, storage.bytes.data(), storage.bytes.size(), &sell), GW_OK);
      if (rows) EXPECT_EQ(csr_to_sell(Ctx{}, a, sigma, storage.bytes.data(), 8, &sell), GW_ERROR_INVALID_VALUE);
      for (auto [alpha, beta] : {std::pair{1.0f, 0.0f}, {2.0f, -0.5f}}) {
        std::vector<double> expected(static_cast<size_t>(rows));
        for (size_t r = 0; r < size_t(rows); r++) {  // the products are exact in double
          double sum = 0;
          for (int32_t i = rowptr[r]; i < rowptr[r + 1]; i++) sum += double(val[size_t(i)]) * x_values[size_t(col[size_t(i)])];
          expected[r] = alpha * sum + (beta == 0 ? 0 : beta * y0[r]);
        }
        std::vector<float> start = y0;
        if (beta == 0) std::fill(start.begin(), start.end(), NAN);  // must not be read
        for (bool use_sell : {false, true}) {
          Guarded<float> y(start);
          ASSERT_EQ(use_sell ? spmv(Ctx{}, sell, x.data(), y.data(), alpha, beta) : spmv(Ctx{}, a, x.data(), y.data(), alpha, beta), GW_OK);
          for (size_t r = 0; r < size_t(rows); r++) {
            if (std::isfinite(expected[r])) ASSERT_NEAR(y[r], expected[r], 0.5 + std::fabs(expected[r]) * 1e-5) << r << (use_sell ? " sell" : " csr");
            else ASSERT_FALSE(std::isfinite(y[r])) << r;
          }
        }
      }
    }
  }
}

// ---- random numbers -----------------------------------------------------------------------------------------------------------------------------------------------------------

void reference_philox(uint64_t key, uint64_t counter_hi, uint64_t block, uint32_t out[4]) {
  uint32_t c[4] = {uint32_t(block), uint32_t(block >> 32), uint32_t(counter_hi), uint32_t(counter_hi >> 32)}, k0 = uint32_t(key), k1 = uint32_t(key >> 32);
  for (int r = 0; r < 10; r++, k0 += 0x9E3779B9u, k1 += 0xBB67AE85u) {
    const uint64_t p0 = uint64_t(0xD2511F53u) * c[0], p1 = uint64_t(0xCD9E8D57u) * c[2];
    const uint32_t n[4] = {uint32_t(p1 >> 32) ^ c[1] ^ k0, uint32_t(p1), uint32_t(p0 >> 32) ^ c[3] ^ k1, uint32_t(p0)};
    std::copy(n, n + 4, c);
  }
  std::copy(c, c + 4, out);
}

TEST(Prim, PhiloxKnownAnswers) {  // from the Random123 distribution, kat_vectors
  uint32_t w[4];
  ASSERT_EQ(rng_bits(Ctx{}, Philox{}, 0, w, 4), GW_OK);
  EXPECT_EQ(std::vector<uint32_t>(w, w + 4), (std::vector<uint32_t>{0x6627e8d5, 0xe169c58d, 0xbc57ac4c, 0x9b00dbd8}));
  uint32_t r[4];
  reference_philox(0x299f31d0a4093822ull, 0x0370734413198a2eull, 0x85a308d3243f6a88ull, r);
  EXPECT_EQ(std::vector<uint32_t>(r, r + 4), (std::vector<uint32_t>{0xd16cfe09, 0x94fdcceb, 0x5001e420, 0x24126ea1}));
}

TEST(Prim, RandomWordsDoNotDependOnHowTheStreamIsCut) {
  const Philox g{0x0123456789abcdefull, 0xfedcba9876543210ull};
  for (uint64_t first : {uint64_t(0), uint64_t(1), uint64_t(62), (uint64_t(1) << 34) - 6}) {
    for (size_t n : kSizes) {
      Guarded<uint32_t> bits(n);
      Guarded<float> numbers(n);
      ASSERT_EQ(rng_bits(Ctx{}, g, first, bits.data(), n), GW_OK);
      ASSERT_EQ(rng_uniform(Ctx{}, g, first, numbers.data(), n), GW_OK);
      for (size_t i = 0; i < n; i++) {
        uint32_t w[4];
        reference_philox(g.key, g.counter_hi, (first + i) / 4, w);
        ASSERT_EQ(bits[i], w[(first + i) % 4]) << first << " + " << i;
        ASSERT_EQ(numbers[i], float(w[(first + i) % 4] >> 8) * 0x1p-24f);
      }
      if (first % 2) {
        if (n) EXPECT_EQ(rng_normal(Ctx{}, g, first, numbers.data(), n), GW_ERROR_INVALID_VALUE);
        continue;
      }
      ASSERT_EQ(rng_normal(Ctx{}, g, first, numbers.data(), n), GW_OK);
      for (size_t i = 0; i < n; i++) {
        const uint32_t a = bits[i & ~size_t(1)];
        uint32_t w[4];
        reference_philox(g.key, g.counter_hi, (first + (i | 1)) / 4, w);
        const double u = ((a >> 8) + 1) * 0x1p-24, angle = 2 * M_PI * w[(first + (i | 1)) % 4] * 0x1p-32;
        ASSERT_NEAR(numbers[i], std::sqrt(-2 * std::log(u)) * (i % 2 ? std::sin(angle) : std::cos(angle)), 2e-6) << i;
      }
    }
  }
}

// ---- how primitives are called -------------------------------------------------------------------------------------------------------------------------------------------------

TEST(Prim, BadArgumentsAreErrors) {
  std::vector<float> x(100000), y(100000);
  std::vector<uint8_t> flags(100000, 1);
  float out;
  size_t kept;
  uint32_t index;
  EXPECT_EQ(reduce(Ctx{}, x.data(), 10, Op::Xor, 0.0f, &out), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(reduce<float>(Ctx{}, nullptr, 10, Op::Add, 0.0f, &out), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(compress(Ctx{}, x.data(), flags.data(), y.data(), x.size(), &kept), GW_ERROR_INVALID_VALUE) << "no scratch";
  EXPECT_EQ(sort_keys(Ctx{}, x.data(), y.data(), x.size(), 0, 32, false), GW_ERROR_INVALID_VALUE) << "no scratch";
  EXPECT_EQ(sort_keys(Ctx{}, x.data(), y.data(), 10, 8, 4, false), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(sort_keys(Ctx{}, x.data(), y.data(), 10, 0, 33, false), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(topk(Ctx{}, x.data(), 10, 11, &out, &index), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(histogram_even(Ctx{}, x.data(), 10, 1.0f, 1.0f, 4, &index), GW_ERROR_INVALID_VALUE);
  EXPECT_LT(estimate_ns("no such primitive", 10, 4), 0);
  EXPECT_GT(estimate_ns("sort_keys", 1 << 20, 4), 0);
}

TEST(Prim, TwoHostThreadsAtTheSameTime) {
  auto work = [](uint64_t seed) {
    for (int round = 0; round < 5; round++) {
      const size_t n = 150000 + seed;
      std::vector<uint32_t> k = make_keys<uint32_t>(n, Keys::Random), tmp(n), expected = k;
      std::sort(expected.begin(), expected.end());
      Memory memory(std::max(sort_scratch(n, 4, 0), scan_scratch<uint32_t>(n)));
      ASSERT_EQ(sort_keys(memory.ctx(), k.data(), tmp.data(), n, 0, 32, false), GW_OK);
      ASSERT_EQ(k, expected);
      ASSERT_EQ(scan(memory.ctx(), k.data(), tmp.data(), n, Op::Max, 0u, false), GW_OK);
      ASSERT_EQ(tmp, expected);
    }
  };
  std::thread other(work, 1);
  work(2);
  other.join();
}

TEST(Prim, InsideARegion) {
  constexpr uint32_t kChunks = 4;
  static std::vector<uint32_t> data[kChunks];  // results are checked outside: gtest failures inside a region could unwind it
  static gwResult results[kChunks];
  const size_t n = 100000;
  std::vector<uint32_t> tmp[kChunks];
  std::vector<Memory> memory;
  for (uint32_t c = 0; c < kChunks; c++) {
    data[c] = make_keys<uint32_t>(n + c, Keys::Random);
    tmp[c].resize(n + c);
    memory.emplace_back(sort_scratch(n + c, 4, 0));
  }
  struct Job { std::vector<uint32_t>* tmp; Memory* memory; } job{tmp, memory.data()};
  rt::parallel_for(kChunks, 1, [](void* p, uint32_t begin, uint32_t end, uint32_t) {
    const Job& j = *static_cast<Job*>(p);
    for (uint32_t c = begin; c < end; c++) results[c] = sort_keys(j.memory[c].ctx(), data[c].data(), j.tmp[c].data(), data[c].size(), 0, 32, true);
  }, &job);
  for (uint32_t c = 0; c < kChunks; c++) {
    EXPECT_EQ(results[c], GW_OK);
    EXPECT_TRUE(std::is_sorted(data[c].begin(), data[c].end(), std::greater<>()));
  }
}

}  // namespace
