// fft.h - Fourier transforms from generated machine code. Module: fft.
//
// Conventions of cuFFT: unnormalised, sign -1 forward and +1 inverse, interleaved complex numbers, real transforms store n/2+1 complex numbers along the last
// axis. The implementation behind gw::prim::fft_* and behind the cuFFT shim (cufft.h).
//
//   any length: factors 2 3 5 7 11 13 directly, others by Bluestein's algorithm; rank 1 to 3; fp32 and fp64; any strides
//   threads: runs on the ghostwarp pool; inside a region on the calling slot alone
//   accuracy: relative rms error about 0.5 (fp32: 6e-8 .. 2e-7, fp64: 1e-16 .. 4e-16) ulp * log(n) or less, see tests
//   without AVX-512 a portable implementation answers (correct, slow)
#pragma once
#include <cstddef>
#include <cstdint>

#include "ghostwarp/ghostwarp.h"

#pragma GCC visibility push(default)
namespace gw::fft {

enum class Type : uint8_t { C2C, R2C, C2R, Z2Z, D2Z, Z2D };  // same order as gw::prim::FftType

// `batch` transforms of a rank-dimensional array. Element (b, x0, x1, x2) is at b * dist + x0 * stride[0] + x1 * stride[1] + x2 * stride[2]; the last axis is the
// one that is halved in real transforms. Distances and strides count elements of the type found on that side.
struct Desc {
  Type type = Type::C2C;
  uint32_t rank = 1;
  int64_t n[3] = {1, 1, 1};
  int64_t istride[3] = {1, 1, 1}, ostride[3] = {1, 1, 1};
  int64_t batch = 1, idist = 0, odist = 0;
};

// One thread; reference implementation; choose by timing candidates instead of the cost model; do not regroup large multi-dimensional transforms into tiles (for
// comparisons).
enum PlanFlags : uint32_t { kSerial = 1, kPortable = 2, kMeasure = 4, kNoTiles = 8 };

struct Plan;                                            // immutable, may be shared by threads
gwResult plan(Plan** out, const Desc& d, uint32_t flags = 0);
// The layout arguments of cufftPlanMany. inembed / onembed null: contiguous arrays (then the strides are ignored as in cuFFT, unless keep_strides).
gwResult plan_many(Plan** out, uint32_t rank, const int64_t* n, const int64_t* inembed, int64_t istride, int64_t idist, const int64_t* onembed, int64_t ostride,
                   int64_t odist, Type type, int64_t batch, uint32_t flags = 0, bool keep_strides = false);
void destroy(Plan* p);
size_t scratch_bytes(const Plan* p);                    // shared temporary memory a call needs (any alignment); 0 for small transforms
// scratch may be null: then the call leases memory. inverse is ignored for real transforms. in == out is allowed if the layouts match; for real
// transforms made by plan_many with unit strides and without embedding it selects cuFFT's in-place layout, in which every row of the real side is padded to
// 2 * (n/2 + 1) numbers (and the distance is at least that of such an array).
// serial: on the calling thread only.
gwResult exec(const Plan* p, const void* in, void* out, bool inverse, void* scratch = nullptr, size_t scratch_size = 0, bool serial = false);
// Bytes from the first element to behind the last one that a call may touch.
void span_bytes(const Plan* p, bool in_place, size_t* in, size_t* out);
// One line: algorithm, radices, code size. For logs and benchmarks. Valid until the plan is destroyed.
const char* describe(const Plan* p);

}  // namespace gw::fft
#pragma GCC visibility pop
