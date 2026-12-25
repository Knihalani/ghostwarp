// fft_kernels.h - the inner loops of fft.cpp: transforms of L lines at once, one line per vector lane (L = 16 floats or 8 doubles).
//
// Work format: element i of all lines is one Column, the real parts in one vector and the imaginary parts in the next.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw::prim {

template <class T> inline constexpr int kFftLanes = 64 / sizeof(T);

// One pass of a Stockham transform of length n = before * radix * after. `before`: product of the radices of earlier passes.
struct FftPass { uint32_t radix, before, after; size_t twiddles; };  // twiddles: offset, in complex numbers, of `after` groups of radix - 1

template <class T> struct FftKernels {
  // Forward transform of n Columns at `work`, with room for another n behind them. Returns where the result is: work or work + 2 n L.
  T* (*transform)(const FftPass* passes, size_t count, const T* twiddles, const T* roots, size_t n, T* work);

  // Moving `lanes` <= L lines between memory and Columns. Element i of line l is complex number i * stride + l * dist. swap exchanges real and imaginary parts, which
  // turns a forward into an inverse transform. Missing lanes are filled with zeros, or not written.
  void (*load)(const T* in, int64_t stride, int64_t dist, int lanes, size_t n, bool swap, T* columns);
  void (*store)(const T* columns, size_t n, bool swap, T* out, int64_t stride, int64_t dist, int lanes);

  // The two halves of the four-step transform, see fft.cpp. Multiplies Column k by base[k] * steps[k] (one complex factor, one Column) and stores tiles of L Columns,
  // transposed, tile t at out + t * tile_distance.
  void (*twiddle_and_store_tiles)(const T* columns, size_t n, const T* base, const T* steps, T* out, size_t tile_distance);
};
extern const FftKernels<float> kBaselineFft32, kAvx512Fft32;
extern const FftKernels<double> kBaselineFft64, kAvx512Fft64;

}  // namespace gw::prim
