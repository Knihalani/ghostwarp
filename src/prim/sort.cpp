// sort.cpp - stable radix sort of keys, or of keys with values.
//
// Keys are compared through their image: an unsigned number in the order of the keys, cut to the bits that take part. Large inputs are first partitioned by the top
// bits of the image into buckets that fit the L2 cache, by all slots together; then every bucket is sorted on its own by a radix sort from the lowest digit
// up (`sort_bucket`), or by quicksort if there are no values and AVX-512 (`quicksort_bucket`). If the top bits split the keys badly, all slots together run the lowest-digit-first sort on the whole input instead.
//
// Partitioning collects the elements of a bucket in a buffer of one or a few cache lines and writes whole lines: the CPU then handles as many output positions as there
// are buffers in L2, not as many as TLB entries, and large outputs can be written past the caches.
#include <bit>
#include <utility>

#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kBucketSize = size_t(1) << 14;    // elements a bucket should have
constexpr size_t kLocalLimit = size_t(1) << 16;    // up to here one slot sorts everything as one bucket
constexpr int kMinTopBits = 3, kMaxTopBits = 11, kDigitBits = 8;
constexpr size_t kMaxBuckets = size_t(1) << kMaxTopBits;

struct None {};  // the value type of sort_keys
template <class V> constexpr bool kHasValues = !std::is_same_v<V, None>;

template <size_t> struct UintOf;
template <> struct UintOf<1> { using type = uint8_t; };
template <> struct UintOf<2> { using type = uint16_t; };
template <> struct UintOf<4> { using type = uint32_t; };
template <> struct UintOf<8> { using type = uint64_t; };

// The order: images of keys, `bits` wide.
template <class K> struct Order {
  using U = typename UintOf<sizeof(K)>::type;
  static constexpr int kBits = 8 * sizeof(K);
  static constexpr U kSign = U(U(1) << (kBits - 1));
  U flip;     // all ones for descending order
  int shift;  // = bit_lo
  U mask;

  Order(int bit_lo, int bit_hi, bool descending)
      : flip(descending ? U(~U(0)) : U(0)), shift(bit_lo), mask(U(bit_hi - bit_lo == kBits ? ~U(0) : (U(1) << (bit_hi - bit_lo)) - 1)) {}

  // True if equal images mean equal keys: then `key_of` is the inverse, and stability means nothing without values.
  bool uses_all_bits() const { return shift == 0 && mask == U(~U(0)); }
  K key_of(U image) const {
    U u = image ^ flip;
    if constexpr (std::is_floating_point_v<K>) u ^= U(~std::make_signed_t<U>(u) >> (kBits - 1)) | kSign;
    else if constexpr (std::is_signed_v<K>) u ^= kSign;
    K key;
    std::memcpy(&key, &u, sizeof key);
    return key;
  }

  U operator()(K key) const {
    U u;
    std::memcpy(&u, &key, sizeof u);
    if constexpr (std::is_floating_point_v<K>) u ^= U(std::make_signed_t<U>(u) >> (kBits - 1)) | kSign;  // negative numbers: larger magnitudes come first
    else if constexpr (std::is_signed_v<K>) u ^= kSign;
    return U(U(u ^ flip) >> shift) & mask;
  }
};

template <class K, class V> struct Array {
  K* keys;
  V* vals;
  Array operator+(size_t i) const { return {keys + i, kHasValues<V> ? vals + i : vals}; }
  void put(size_t i, const Array& from, size_t j) const {
    keys[i] = from.keys[j];
    if constexpr (kHasValues<V>) vals[i] = from.vals[j];
  }
  void copy_from(const Array& from, size_t n) const {
    std::memcpy(keys, from.keys, n * sizeof(K));
    if constexpr (kHasValues<V>) std::memcpy(vals, from.vals, n * sizeof(V));
  }
};

// ---- one bucket ---------------------------------------------------------------------------------------------------------------------------------------------------

template <class K, class V> void insertion_sort(const Order<K>& order, const Array<K, V>& a, size_t n) {
  for (size_t i = 1; i < n; i++) {
    const K key = a.keys[i];
    const auto image = order(key);
    size_t j = i;
    if (!(order(a.keys[j - 1]) > image)) continue;
    [[maybe_unused]] V val{};
    if constexpr (kHasValues<V>) val = a.vals[i];
    for (; j > 0 && order(a.keys[j - 1]) > image; j--) a.put(j, a, j - 1);
    a.keys[j] = key;
    if constexpr (kHasValues<V>) a.vals[j] = val;
  }
}

// Sorts by bits [0, bits) of the image, given that all elements agree in the bits above. The result is in `b` if result_in_b, otherwise in `a`; the other is overwritten.
template <class K, class V> void sort_bucket(const Order<K>& order, const Array<K, V>& a, const Array<K, V>& b, size_t n, int bits, bool result_in_b) {
  constexpr size_t kInsertion = 24;
  constexpr int kMaxPasses = 4;
  if (n <= kInsertion || bits == 0) {
    if (bits) insertion_sort(order, a, n);
    if (result_in_b) b.copy_from(a, n);
    return;
  }
  // Wide keys: sort by their top 24 bits, which leaves few ties if there are many different keys, then sort the ties.
  const int skipped = bits > kMaxPasses * kDigitBits ? bits - 3 * kDigitBits : 0;
  const int passes = div_ceil(bits - skipped, kDigitBits), width = int(div_ceil(size_t(bits - skipped), size_t(passes)));
  const uint32_t digit_mask = (1u << width) - 1;

  uint32_t counts[kMaxPasses][1 << kDigitBits] = {};
  for (size_t i = 0; i < n; i++) {
    uint64_t u = uint64_t(order(a.keys[i])) >> skipped;
    for (int p = 0; p < passes; p++, u >>= width) counts[p][u & digit_mask]++;
  }
  Array<K, V> from = a, to = b;
  for (int p = 0; p < passes; p++) {
    uint32_t* next = counts[p];
    const int shift = skipped + p * width;
    if (next[(uint64_t(order(from.keys[0])) >> shift) & digit_mask] == n) continue;  // all elements have the same digit
    uint32_t sum = 0;
    for (uint32_t d = 0; d <= digit_mask; d++) sum += std::exchange(next[d], sum);
    for (size_t i = 0; i < n; i++) to.put(next[(uint64_t(order(from.keys[i])) >> shift) & digit_mask]++, from, i);
    std::swap(from, to);
  }
  const Array<K, V>& result = result_in_b ? b : a;
  if (from.keys != result.keys) result.copy_from(from, n);

  if (skipped) {
    const Array<K, V>& other = result_in_b ? a : b;
    for (size_t begin = 0; begin < n;) {
      const uint64_t top = uint64_t(order(result.keys[begin])) >> skipped;
      size_t end = begin + 1;
      while (end < n && uint64_t(order(result.keys[end])) >> skipped == top) end++;
      if (end - begin > 1) sort_bucket(order, result + begin, other + begin, end - begin, skipped, false);
      begin = end;
    }
  }
}

// The same for keys of 32 bits without values, about twice as fast. False if this is not such a case; then nothing has changed.
template <class K, class V> bool quicksort_bucket(const Order<K>& order, const Array<K, V>& a, const Array<K, V>& b, size_t n, int bits, bool result_in_b) {
  constexpr int kFewBits = 16;  // two passes of the radix sort at most
  if constexpr (!kHasValues<V> && sizeof(K) == 4) {
    if (bits <= kFewBits || !order.uses_all_bits() || isa() < Isa::Avx512Base) return false;
    using Image __attribute__((may_alias)) = uint32_t;
    K* const result = result_in_b ? b.keys : a.keys;
    auto* images = reinterpret_cast<Image*>(result);
    for (size_t i = 0; i < n; i++) images[i] = order(a.keys[i]);
    const bool sorted = quicksort_avx512(images, n);
    for (size_t i = 0; i < n; i++) result[i] = order.key_of(images[i]);
    if (!sorted) {
      if (result_in_b) a.copy_from(b, n);
      sort_bucket(order, a, b, n, bits, result_in_b);
    }
    return true;
  }
  return false;
}

// ---- partition ---------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> void stream_lines(T* to, const T* from, size_t bytes) {
  using Half = long long __attribute__((vector_size(32)));
  for (size_t i = 0; i < bytes / sizeof(Half); i++) __builtin_nontemporal_store(reinterpret_cast<const Half*>(from)[i], reinterpret_cast<Half*>(to) + i);
}

// Moves the elements of from[0, n) to to[next[d]++], where d is the digit at `shift`.
template <class K, class V> void scatter(const Order<K>& order, const Array<K, V>& from, size_t n, const Array<K, V>& to, size_t* next, int shift, size_t buckets, bool stream, void* scratch) {
  constexpr size_t kValueBytes = kHasValues<V> ? sizeof(V) : sizeof(K);
  constexpr size_t kLine = kCacheLine / std::min(sizeof(K), kValueBytes);  // elements that are written together: whole cache lines of both arrays
  struct alignas(kCacheLine) Keys { K keys[kLine]; };
  struct alignas(kCacheLine) Pairs { K keys[kLine]; V vals[kLine]; };
  using Buffer = std::conditional_t<kHasValues<V>, Pairs, Keys>;
  static_assert(sizeof(Buffer) * (sizeof(K) == 1 ? 256 : kMaxBuckets) + 2 * kMaxBuckets * sizeof(size_t) <= size_t(1) << 20);  // guaranteed size of worker scratch
  size_t* start = align_up<size_t>(scratch);
  Buffer* buffers = align_up<Buffer>(start + buckets);
  std::memcpy(start, next, buckets * sizeof(size_t));
  const size_t digit_mask = buckets - 1;

  // Element p of the output waits in slot p % kLine of its buffer.
  auto flush = [&](size_t d, size_t begin, size_t end) {
    const Buffer& b = buffers[d];
    const size_t offset = begin % kLine, count = end - begin;
    if (stream && count == kLine) {
      stream_lines(to.keys + begin, b.keys, sizeof b.keys);
      if constexpr (kHasValues<V>) stream_lines(to.vals + begin, b.vals, sizeof b.vals);
    } else {
      std::memcpy(to.keys + begin, b.keys + offset, count * sizeof(K));
      if constexpr (kHasValues<V>) std::memcpy(to.vals + begin, b.vals + offset, count * sizeof(V));
    }
  };
  for (size_t i = 0; i < n; i++) {
    const size_t d = size_t(uint64_t(order(from.keys[i])) >> shift) & digit_mask;
    const size_t p = next[d]++, slot = p % kLine;
    buffers[d].keys[slot] = from.keys[i];
    if constexpr (kHasValues<V>) buffers[d].vals[slot] = from.vals[i];
    if (slot == kLine - 1) flush(d, std::max(start[d], p + 1 - kLine), p + 1);
  }
  for (size_t d = 0; d < buckets; d++) {
    const size_t begin = std::max(start[d], next[d] / kLine * kLine);
    if (begin < next[d]) flush(d, begin, next[d]);
  }
  if (stream) __builtin_ia32_sfence();
}

// ---- all slots together ----------------------------------------------------------------------------------------------------------------------------------------------------

template <class K, class V> class Sorter {
 public:
  Sorter(const Ctx& c, const Order<K>& order, Array<K, V> data, Array<K, V> tmp, size_t n, int bits)
      : ctx_(c), order_(order), data_(data), tmp_(tmp), n_(n), bits_(bits), run_(c), parts_(run_.slots()) {}

  gwResult sort() {
    if (n_ <= kLocalLimit) {
      run_.blocks(1, 0, [&](size_t, uint32_t) { sort_one(data_, tmp_, n_, bits_, false); });
      return run_.result();
    }
    Scratch scratch(ctx_);
    counts_ = scratch.take<size_t>(parts_ * kMaxBuckets);
    starts_ = scratch.take<size_t>(kMaxBuckets + 1);
    if (!counts_ || !starts_) return GW_ERROR_INVALID_VALUE;
    drop_constant_top_bits();
    if (bits_ == 0 || run_.result() != GW_OK) return run_.result();

    int top = kMinTopBits;
    while (top < kMaxTopBits && (n_ >> top) > kBucketSize) top++;
    top = std::min(top, bits_);
    count_digits(data_, bits_ - top, top);
    if (run_.result() != GW_OK) return run_.result();
    if (is_unbalanced(top)) {
      sort_lowest_digit_first();
    } else {
      move(data_, tmp_, bits_ - top, top);
      run_.blocks(size_t(1) << top, double(n_ >> top) * 3, [&](size_t d, uint32_t) {
        sort_one(tmp_ + starts_[d], data_ + starts_[d], starts_[d + 1] - starts_[d], bits_ - top, true);
      });
    }
    return run_.result();
  }

 private:
  void sort_one(const Array<K, V>& a, const Array<K, V>& b, size_t n, int bits, bool result_in_b) const {
    if (!quicksort_bucket(order_, a, b, n, bits, result_in_b)) sort_bucket(order_, a, b, n, bits, result_in_b);
  }
  size_t part_begin(size_t part) const { return n_ / parts_ * part + std::min(part, n_ % parts_); }
  size_t part_size(size_t part) const { return part_begin(part + 1) - part_begin(part); }

  // Narrows bits_ if all images agree in their top bits. A sample decides whether it is worth looking at all of them.
  void drop_constant_top_bits() {
    const uint64_t first = order_(data_.keys[0]);
    uint64_t sample = 0;
    constexpr size_t kSamples = 1024;
    run_.blocks(1, 0, [&](size_t, uint32_t) { for (size_t i = 0; i < kSamples; i++) sample |= order_(data_.keys[n_ / kSamples * i]) ^ first; });
    if (run_.result() != GW_OK || std::bit_width(sample) == bits_) return;
    run_.blocks(parts_, double(n_ / parts_) * 0.1, [&](size_t part, uint32_t) {
      uint64_t differences = 0;
      const size_t end = part_begin(part + 1);
      for (size_t i = part_begin(part); i < end; i++) differences |= order_(data_.keys[i]) ^ first;
      counts_[part] = differences;
    });
    if (run_.result() != GW_OK) return;
    uint64_t all = 0;
    for (size_t part = 0; part < parts_; part++) all |= counts_[part];
    bits_ = std::bit_width(all);
  }

  // counts_: for each part and digit, where the first such element of the part goes. starts_: where each digit starts.
  void count_digits(const Array<K, V>& from, int shift, int width) {
    const size_t buckets = size_t(1) << width;
    run_.blocks(parts_, double(n_ / parts_) * 0.5, [&](size_t part, uint32_t) {
      size_t* counts = counts_ + part * kMaxBuckets;
      std::memset(counts, 0, buckets * sizeof(size_t));
      const size_t end = part_begin(part + 1);
      for (size_t i = part_begin(part); i < end; i++) counts[size_t(uint64_t(order_(from.keys[i])) >> shift) & (buckets - 1)]++;
    });
    if (run_.result() != GW_OK) return;
    size_t sum = 0;
    for (size_t d = 0; d < buckets; d++) {
      starts_[d] = sum;
      for (size_t part = 0; part < parts_; part++) sum += std::exchange(counts_[part * kMaxBuckets + d], sum);
    }
    starts_[buckets] = sum;
  }
  void move(const Array<K, V>& from, const Array<K, V>& to, int shift, int width) {
    bool stream = use_streaming(ctx_, to.keys, n_ * sizeof(K));
    if constexpr (kHasValues<V>) stream = stream && reinterpret_cast<uintptr_t>(to.vals) % kCacheLine == 0;
    run_.blocks(parts_, double(n_ / parts_) * 2, [&](size_t part, uint32_t slot) {
      scatter(order_, from + part_begin(part), part_size(part), to, counts_ + part * kMaxBuckets, shift, size_t(1) << width, stream, rt::worker_ctx(slot).scratch);
    });
  }

  // True if so many elements are in buckets beyond the L2 cache that sorting those would take longer, or would leave slots without work.
  bool is_unbalanced(int top) const {
    constexpr size_t kTooLarge = kBucketSize * 8;
    size_t in_large_buckets = 0;
    if (bits_ == top) return false;  // the partition is the whole sort
    for (size_t d = 0; d < size_t(1) << top; d++)
      if (const size_t size = starts_[d + 1] - starts_[d]; size > kTooLarge) in_large_buckets += size;
    return in_large_buckets > n_ / 8;
  }

  void sort_lowest_digit_first() {
    Array<K, V> from = data_, to = tmp_;
    const int passes = int(div_ceil(size_t(bits_), size_t(kDigitBits))), width = int(div_ceil(size_t(bits_), size_t(passes)));
    for (int p = 0; p < passes && run_.result() == GW_OK; p++) {
      const int shift = p * width;
      count_digits(from, shift, width);
      if (run_.result() != GW_OK) return;
      if (const size_t d = size_t(uint64_t(order_(from.keys[0])) >> shift) & ((size_t(1) << width) - 1); starts_[d + 1] - starts_[d] == n_) continue;
      move(from, to, shift, width);
      std::swap(from, to);
    }
    if (from.keys == data_.keys) return;
    run_.blocks(parts_, double(n_ / parts_) * 0.3, [&](size_t part, uint32_t) { (data_ + part_begin(part)).copy_from(from + part_begin(part), part_size(part)); });
  }

  const Ctx& ctx_;
  Order<K> order_;
  Array<K, V> data_, tmp_;
  size_t n_;
  int bits_;
  Run run_;
  size_t parts_;
  size_t *counts_ = nullptr, *starts_ = nullptr;
};

template <class K, class V> gwResult sort(const Ctx& c, const Array<K, V>& data, const Array<K, V>& tmp, size_t n, int bit_lo, int bit_hi, bool descending) {
  if (bit_lo < 0 || bit_hi > int(8 * sizeof(K)) || bit_lo > bit_hi) return GW_ERROR_INVALID_VALUE;
  if (n < 2 || bit_lo == bit_hi) return GW_OK;
  if (!data.keys || !tmp.keys || (kHasValues<V> && (!data.vals || !tmp.vals))) return GW_ERROR_INVALID_VALUE;
  return Sorter<K, V>(c, Order<K>(bit_lo, bit_hi, descending), data, tmp, n, bit_hi - bit_lo).sort();
}

}  // namespace

size_t sort_scratch(size_t n, size_t, size_t) {
  return n <= kLocalLimit ? 0 : scratch_for<size_t>(rt::num_slots() * kMaxBuckets) + scratch_for<size_t>(kMaxBuckets + 1);
}
template <class K> gwResult sort_keys(const Ctx& c, K* keys, K* tmp, size_t n, int bit_lo, int bit_hi, bool descending) {
  return sort<K, None>(c, {keys, nullptr}, {tmp, nullptr}, n, bit_lo, bit_hi, descending);
}
template <class K, class V> gwResult sort_pairs(const Ctx& c, K* keys, V* vals, K* tmp_keys, V* tmp_vals, size_t n, int bit_lo, int bit_hi, bool descending) {
  return sort<K, V>(c, {keys, vals}, {tmp_keys, tmp_vals}, n, bit_lo, bit_hi, descending);
}

#define GW_INSTANTIATE(K) \
  template gwResult sort_keys(const Ctx&, K*, K*, size_t, int, int, bool); \
  template gwResult sort_pairs(const Ctx&, K*, uint32_t*, K*, uint32_t*, size_t, int, int, bool); \
  template gwResult sort_pairs(const Ctx&, K*, uint64_t*, K*, uint64_t*, size_t, int, int, bool);
GW_INSTANTIATE(uint8_t) GW_INSTANTIATE(uint16_t) GW_INSTANTIATE(int32_t) GW_INSTANTIATE(uint32_t)
GW_INSTANTIATE(int64_t) GW_INSTANTIATE(uint64_t) GW_INSTANTIATE(float) GW_INSTANTIATE(double)

}  // namespace gw::prim
