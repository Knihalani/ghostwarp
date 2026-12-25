// quicksort_avx512.cpp - quicksort of unsigned integers with AVX-512, for inputs that fit the L2 cache. See kernels.h.
//
// Partitions move a vector at a time with vpcompress. Up to 16 vectors are sorted by a merge network. Nothing here may come from the standard library: this file is
// compiled for AVX-512, and the linker could pick its copy of an inline function for everybody.
#include <immintrin.h>

#include "prim/kernels.h"

#define GW_INLINE static inline __attribute__((always_inline))

namespace gw::prim {
namespace {

template <class T> inline constexpr int kLanes = 64 / sizeof(T);
template <class T> using Vec = T __attribute__((vector_size(64)));

template <class T> GW_INLINE Vec<T> load(const T* p) { return (Vec<T>)_mm512_loadu_si512(p); }
template <class T> GW_INLINE void store(T* p, Vec<T> v) { _mm512_storeu_si512(p, (__m512i)v); }
template <class T> GW_INLINE Vec<T> smaller(Vec<T> a, Vec<T> b) { return a < b ? a : b; }
template <class T> GW_INLINE Vec<T> larger(Vec<T> a, Vec<T> b) { return a < b ? b : a; }

// The lanes in `mask`, packed: written to p, p + 1, ... and nothing behind them, or as a vector.
GW_INLINE void store_packed(uint32_t* p, uint32_t mask, Vec<uint32_t> v) { _mm512_mask_compressstoreu_epi32(p, __mmask16(mask), (__m512i)v); }
GW_INLINE void store_packed(uint64_t* p, uint32_t mask, Vec<uint64_t> v) { _mm512_mask_compressstoreu_epi64(p, __mmask8(mask), (__m512i)v); }
GW_INLINE Vec<uint32_t> packed(uint32_t mask, Vec<uint32_t> v) { return (Vec<uint32_t>)_mm512_maskz_compress_epi32(__mmask16(mask), (__m512i)v); }
GW_INLINE Vec<uint64_t> packed(uint32_t mask, Vec<uint64_t> v) { return (Vec<uint64_t>)_mm512_maskz_compress_epi64(__mmask8(mask), (__m512i)v); }
GW_INLINE uint32_t below(Vec<uint32_t> v, uint32_t pivot) { return _mm512_cmplt_epu32_mask((__m512i)v, _mm512_set1_epi32(int(pivot))); }
GW_INLINE uint32_t below(Vec<uint64_t> v, uint64_t pivot) { return _mm512_cmplt_epu64_mask((__m512i)v, _mm512_set1_epi64(int64_t(pivot))); }
// The first `count` lanes only.
GW_INLINE void store_part(uint32_t* p, int count, Vec<uint32_t> v) { _mm512_mask_storeu_epi32(p, __mmask16(0xffffu >> (16 - count)), (__m512i)v); }
GW_INLINE void store_part(uint64_t* p, int count, Vec<uint64_t> v) { _mm512_mask_storeu_epi64(p, __mmask8(0xffu >> (8 - count)), (__m512i)v); }
GW_INLINE Vec<uint32_t> load_part(const uint32_t* p, int count, uint32_t fill) {
  return (Vec<uint32_t>)_mm512_mask_loadu_epi32(_mm512_set1_epi32(int(fill)), __mmask16(0xffffu >> (16 - count)), p);
}
GW_INLINE Vec<uint64_t> load_part(const uint64_t* p, int count, uint64_t fill) {
  return (Vec<uint64_t>)_mm512_mask_loadu_epi64(_mm512_set1_epi64(int64_t(fill)), __mmask8(0xffu >> (8 - count)), p);
}

// ---- merge network -----------------------------------------------------------------------------------------------------------------------------------------------

template <int... I> struct Indices {};
template <int N, int... I> struct MakeIndices : MakeIndices<N - 1, N - 1, I...> {};
template <int... I> struct MakeIndices<0, I...> { using type = Indices<I...>; };
template <class T> using LaneIndices = typename MakeIndices<kLanes<T>>::type;

template <class F, int... I> GW_INLINE void repeat(F&& f, Indices<I...>) { (f(I), ...); }  // f(0), f(1), ...: a loop that is unrolled before all others

// Compares lane i with lane i ^ kXor. The smaller value goes to the lane where bit kUpper of the number is 0.
template <int kXor, int kUpper, class T, int... I> GW_INLINE Vec<T> exchange_lanes(Vec<T> v, Indices<I...>) {
  const Vec<T> other = __builtin_shufflevector(v, v, (I ^ kXor)...);
  return __builtin_shufflevector(smaller<T>(v, other), larger<T>(v, other), ((I & kUpper) ? I + kLanes<T> : I)...);
}
// Merges the two sorted halves of every block of `block` lanes; or, if `bitonic`, sorts blocks that are bitonic already.
template <int block, bool bitonic, class T> GW_INLINE Vec<T> merge_lanes(Vec<T> v) {
  if constexpr (block > 1) {
    v = exchange_lanes<bitonic ? block / 2 : block - 1, block / 2, T>(v, LaneIndices<T>());
    v = merge_lanes<block / 2, true, T>(v);
  }
  return v;
}
template <class T, int... I> GW_INLINE Vec<T> reverse(Vec<T> v, Indices<I...>) { return __builtin_shufflevector(v, v, (kLanes<T> - 1 - I)...); }
template <class T> GW_INLINE void exchange(Vec<T>& a, Vec<T>& b) {
  const Vec<T> low = smaller<T>(a, b);
  b = larger<T>(a, b);
  a = low;
}

// Four vectors: sorts the columns and transposes every 4 x 4 block, which leaves sorted runs of four lanes.
template <class T, int... I> GW_INLINE void sort_columns(Vec<T>* v, Indices<I...>) {
  exchange<T>(v[0], v[2]); exchange<T>(v[1], v[3]);
  exchange<T>(v[0], v[1]); exchange<T>(v[2], v[3]);
  exchange<T>(v[1], v[2]);
  constexpr int L = kLanes<T>;
  const Vec<T> a = __builtin_shufflevector(v[0], v[1], ((I & ~3) + (I % 4) / 2 + (I % 2) * L)...), b = __builtin_shufflevector(v[0], v[1], ((I & ~3) + 2 + (I % 4) / 2 + (I % 2) * L)...);
  const Vec<T> c = __builtin_shufflevector(v[2], v[3], ((I & ~3) + (I % 4) / 2 + (I % 2) * L)...), d = __builtin_shufflevector(v[2], v[3], ((I & ~3) + 2 + (I % 4) / 2 + (I % 2) * L)...);
  v[0] = __builtin_shufflevector(a, c, ((I & ~3) + I % 2 + (I & 2) / 2 * L)...);
  v[1] = __builtin_shufflevector(a, c, ((I & ~3) + 2 + I % 2 + (I & 2) / 2 * L)...);
  v[2] = __builtin_shufflevector(b, d, ((I & ~3) + I % 2 + (I & 2) / 2 * L)...);
  v[3] = __builtin_shufflevector(b, d, ((I & ~3) + 2 + I % 2 + (I & 2) / 2 * L)...);
}

// Merges sorted runs of `run` vectors into one of `count`. Vectors behind the last count as filled with the maximum, so exchanges with them are left out.
template <int count, int run, class T> GW_INLINE void merge_runs(Vec<T>* v) {
  if constexpr (run < count) {
    repeat([&](int pair) __attribute__((always_inline)) {
      const int s = 2 * run * pair;
      const int end = s + 2 * run < count ? s + 2 * run : count;
#pragma clang loop unroll(full)
      for (int i = s; i < s + run; i++) {
        const int j = 2 * (s + run) - 1 - i;
        if (j >= count) continue;
        Vec<T> upper = reverse<T>(v[j], LaneIndices<T>());
        exchange<T>(v[i], upper);
        v[j] = reverse<T>(upper, LaneIndices<T>());
      }
#pragma clang loop unroll(full)
      for (int distance = run / 2; distance >= 1; distance /= 2) {
#pragma clang loop unroll(full)
        for (int i = s; i < end; i++) if (!((i - s) & distance) && i + distance < end) exchange<T>(v[i], v[i + distance]);
      }
#pragma clang loop unroll(full)
      for (int i = s; i < end; i++) v[i] = merge_lanes<kLanes<T>, true, T>(v[i]);
    }, typename MakeIndices<(count + run - 1) / (2 * run)>::type());
    merge_runs<count, 2 * run, T>(v);
  }
}

// Sorts n numbers that occupy `count` vectors, the last one perhaps not completely.
template <int count, class T> void sort_vectors(T* x, size_t n) {
  constexpr int L = kLanes<T>;
  const int last = int(n) - (count - 1) * L;
  Vec<T> v[count];
#pragma clang loop unroll(full)
  for (int i = 0; i < count - 1; i++) v[i] = load(x + i * L);
  v[count - 1] = load_part(x + (count - 1) * L, last, T(~T(0)));
  constexpr int kInColumns = count / 4 * 4;
#pragma clang loop unroll(full)
  for (int i = 0; i < kInColumns; i += 4) sort_columns<T>(v + i, LaneIndices<T>());
#pragma clang loop unroll(full)
  for (int i = 0; i < count; i++) {
    if (i >= kInColumns) v[i] = merge_lanes<4, false, T>(merge_lanes<2, false, T>(v[i]));
    v[i] = merge_lanes<8, false, T>(v[i]);
    if constexpr (L == 16) v[i] = merge_lanes<16, false, T>(v[i]);
  }
  merge_runs<count, 1, T>(v);
#pragma clang loop unroll(full)
  for (int i = 0; i < count - 1; i++) store<T>(x + i * L, v[i]);
  store_part(x + (count - 1) * L, last, v[count - 1]);
}

constexpr int kSmallVectors = 16;
template <class T, int... I> GW_INLINE void sort_small(T* x, size_t n, Indices<I...>) {  // n <= kSmallVectors * L
  static constexpr void (*kSort[])(T*, size_t) = {sort_vectors<I + 1, T>...};
  if (n > 1) kSort[(n - 1) / kLanes<T>](x, n);
}
template <class T> void sort_small(T* x, size_t n) { sort_small(x, n, typename MakeIndices<kSmallVectors>::type()); }

// ---- quicksort ---------------------------------------------------------------------------------------------------------------------------------------------------

// About the median of a sample.
template <class T> T choose_pivot(const T* x, size_t n) {
  constexpr size_t kMaxSample = 128;
  const size_t count = n < 2048 ? 16 : n < 65536 ? 64 : kMaxSample, step = n / count;
  T sample[kMaxSample];
  for (size_t i = 0; i < count; i++) sample[i] = x[i * step + i * 7 % step];
  sort_small(sample, count);
  return sample[count / 2];
}

// Moves the numbers below `pivot` to the front and returns how many there are. n >= 3 * kBlock.
//
// In place: the first and the last eight vectors wait in registers and on the stack, which leaves room for a block at both ends together. Then blocks are read
// from the end with less room, and written to both.
template <class T> size_t partition(T* x, size_t n, T pivot) {
  constexpr size_t L = kLanes<T>, kBlock = 8 * L;
  size_t front = 0, back = n;  // written up to here
  auto write = [&](Vec<T> v, bool room_for_a_vector) __attribute__((always_inline)) {
    const uint32_t mask = below(v, pivot);
    const size_t count = size_t(__builtin_popcount(mask));
    if (room_for_a_vector) store<T>(x + front, packed(mask, v));
    else store_packed(x + front, mask, v);
    front += count;
    back -= L - count;
    store_packed(x + back, ~mask, v);
  };

  const size_t rest = n % kBlock, whole = n - rest;
  T saved[kBlock];
  for (size_t i = 0; i < rest; i++) saved[i] = x[whole + i];
  Vec<T> first[8], last[8];
#pragma clang loop unroll(full)
  for (size_t i = 0; i < 8; i++) first[i] = load(x + i * L), last[i] = load(x + whole - kBlock + i * L);

  size_t unread_begin = kBlock, unread_end = whole - kBlock;
  while (unread_begin != unread_end) {
    const T* block;
    if (back - unread_end < unread_begin - front) block = x + (unread_end -= kBlock);
    else block = x + unread_begin, unread_begin += kBlock;
    Vec<T> v[8];
#pragma clang loop unroll(full)
    for (size_t i = 0; i < 8; i++) v[i] = load(block + i * L);
#pragma clang loop unroll(full)
    for (size_t i = 0; i < 8; i++) write(v[i], true);
  }
#pragma clang loop unroll(full)
  for (size_t i = 0; i < 8; i++) write(first[i], false);
#pragma clang loop unroll(full)
  for (size_t i = 0; i < 8; i++) write(last[i], false);
  for (size_t i = 0; i < rest; i++) {
    if (saved[i] < pivot) x[front++] = saved[i];
    else x[--back] = saved[i];
  }
  return front;
}

template <class T> bool quicksort(T* x, size_t n, int depth) {
  while (n > size_t(kSmallVectors) * kLanes<T>) {
    if (depth-- == 0) return false;
    const T pivot = choose_pivot(x, n);
    const size_t count = partition(x, n, pivot);
    if (count == 0) {  // the pivot is the minimum: put all its copies in front, where they stay
      if (pivot == T(~T(0))) return true;
      const size_t copies = partition(x, n, T(pivot + 1));
      x += copies;
      n -= copies;
      continue;
    }
    if (!quicksort(x + count, n - count, depth)) return false;
    n = count;
  }
  sort_small(x, n);
  return true;
}

}  // namespace

constexpr int kMaxDepth = 64;
bool quicksort_avx512(uint32_t* x, size_t n) { return quicksort(x, n, kMaxDepth); }
bool quicksort_avx512(uint64_t* x, size_t n) { return quicksort(x, n, kMaxDepth); }

}  // namespace gw::prim
