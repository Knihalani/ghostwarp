// kernels.h - the inner loops of the primitives, one table per instruction set.
//
// kernels.inl is written with compiler vector types and compiled twice: kernels_baseline.cpp for the build baseline and kernels_avx512.cpp for Isa::Avx512Base,
// which adds intrinsics where AVX-512 has an instruction for the job (compress, gather with a mask). Results are the same bits in both.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include <type_traits>

#include "ghostwarp/prim.h"

namespace gw::prim {

// Loops over values of type T.
template <class T> struct ValueKernels {
  using Image = std::conditional_t<sizeof(T) == 8, int64_t, int32_t>;
  // The reduction of x[0..n), n >= 1, over the fixed tree of reduce.cpp.
  T (*reduce)(const T* x, size_t n, Op op);
  // out[i] = carry op x[0] op ... op x[i], or without x[i] if exclusive, over the fixed tree. out == x is allowed. stream: out is 64-byte aligned, use streaming stores.
  // Returns the last inclusive value.
  T (*scan)(const T* x, T* out, size_t n, Op op, T carry, bool exclusive, bool stream);
  // Copies x[i] with flags[i] != 0 to `kept` and the others to `rest`, if that is not null. Writes exactly as many elements as there are.
  void (*split)(const T* x, const uint8_t* flags, size_t n, T* kept, T* rest);
  // topk compares images: signed integers in the order of the values, where NaN is the lowest and -0 equals +0. Appends (image, first + i) for all x[i] whose image is
  // at least `least`, as long as a full vector has room. Returns the number of elements consumed; *count is advanced.
  size_t (*select_at_least)(const T* x, size_t n, Image least, uint32_t first, Image* images, uint32_t* indices, size_t room, size_t* count);
  // bins[i] = bin of x[i] in histogram_even, or `count` if x[i] is out of range.
  void (*even_bins)(const T* x, size_t n, T lo, T hi, uint32_t count, uint32_t* bins);
};

struct Kernels {
  ValueKernels<int32_t> i32;
  ValueKernels<uint32_t> u32;
  ValueKernels<int64_t> i64;
  ValueKernels<uint64_t> u64;
  ValueKernels<float> f32;
  ValueKernels<double> f64;
  size_t (*count_flags)(const uint8_t* flags, size_t n);                                    // number of nonzero bytes
  // y[r] = alpha * (A x)[r] + beta * y[r]; beta == 0 does not read y.
  void (*spmv_csr)(const CsrView& a, int64_t row_begin, int64_t row_end, const float* x, float* y, float alpha, float beta);
  void (*spmv_sell)(const SellView& a, int64_t chunk_begin, int64_t chunk_end, const float* x, float* y, float alpha, float beta);
  // Words of 16 consecutive Philox blocks, 64 words, starting at counter `block`.
  void (*philox_bits)(uint64_t key, uint64_t counter_hi, uint64_t block, size_t groups, uint32_t* out);
  void (*uniform)(const uint32_t* words, float* out, size_t n);
  void (*normal)(const uint32_t* words, float* out, size_t pairs);                         // Box-Muller; words and out may be the same memory
  void (*transpose32)(const uint32_t* in, size_t ld_in, uint32_t* out, size_t ld_out, size_t rows, size_t cols);  // for blocks that fit the L1 cache
  void (*transpose64)(const uint64_t* in, size_t ld_in, uint64_t* out, size_t ld_out, size_t rows, size_t cols);

  template <class T> const ValueKernels<T>& of() const;
};
template <> inline const ValueKernels<int32_t>& Kernels::of<int32_t>() const { return i32; }
template <> inline const ValueKernels<uint32_t>& Kernels::of<uint32_t>() const { return u32; }
template <> inline const ValueKernels<int64_t>& Kernels::of<int64_t>() const { return i64; }
template <> inline const ValueKernels<uint64_t>& Kernels::of<uint64_t>() const { return u64; }
template <> inline const ValueKernels<float>& Kernels::of<float>() const { return f32; }
template <> inline const ValueKernels<double>& Kernels::of<double>() const { return f64; }

// Sorts x[0..n) in place, fastest while it fits the L2 cache. False if it gave up after too many bad pivots; x is then a permutation of the input. AVX-512 only.
bool quicksort_avx512(uint32_t* x, size_t n);
bool quicksort_avx512(uint64_t* x, size_t n);

extern const Kernels kBaselineKernels, kAvx512Kernels;
const Kernels& kernels();  // for gw::isa()

}  // namespace gw::prim
