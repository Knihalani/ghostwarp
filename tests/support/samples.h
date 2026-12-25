// samples.h - small kernels as PTX and as canonical IR, so that every module can be tested alone. FROZEN CONTRACT.
// Checked by tests/support/samples_test.cpp against reference.h, which runs every GPU thread on an OS thread of its own.
#pragma once
#include <memory>
#include <string_view>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"

namespace gwt {

// void saxpy(int n, float* y, const float* x, float a) { int i = ctaid.x * ntid.x + tid.x; if (i < n) y[i] = a * x[i] + y[i]; }   (two roundings)
extern const std::string_view kSaxpyPtx;
extern const std::string_view kSaxpyIR;      // canonical form
gw::KernelInfo saxpy_info();

// void blocksum(int* out, const int* in): shared int s[ntid]; s[tid] = in[gid]; barrier; if (tid == 0) out[ctaid] = sum over s (sequential loop)
extern const std::string_view kBlockSumIR;
gw::KernelInfo blocksum_info();              // static_shared covers blocks up to 64 threads

// const float coef[2] = {2.5f, -0.75f} in constant memory; struct { const float* x; float* y; int n; } passed by value:
// if (i < n) y[i] = x[i] * coef[0] + coef[1]   (two roundings). Pointers and constants that are not parameters of their own: see Slot in kernel_info.h
extern const std::string_view kAffinePtx;
extern const std::string_view kAffineIR;     // needs symbol coef (8 bytes)
gw::KernelInfo affine_info();

// if (i % 3 != 1) vprintf(tell_format, {i, n}): called once per thread that gets there, in thread order, with a contiguous argument buffer
extern const std::string_view kTellIR;       // needs symbols tell_format (never read) and gw_rt_vprintf
gw::KernelInfo tell_info();

// void locked(int* lock, int* count): while (atomicCAS(lock, 0, 1)); ++*count; atomicExch(lock, 0). Hangs if run in lockstep: may_spin
extern const std::string_view kLockedIR;
gw::KernelInfo locked_info();

// Launch record and packed parameters of one call. Not copyable: launch.params points into it.
struct Call {
  Call(uint32_t grid, uint32_t block, uint32_t shared = 0);
  template <class... A> Call& with(const A&... args) { (push(&args, sizeof args, alignof(A)), ...); return *this; }  // in parameter order
  Call(const Call&) = delete;
  Call& operator=(const Call&) = delete;
  alignas(64) char params[256] = {};
  gw::GwLaunch launch;

 private:
  void push(const void* value, size_t bytes, size_t align);
  size_t used_ = 0;
};

// A saxpy launch with its data: grid.x blocks of block.x threads, n = 5 less than the number of threads.
struct Saxpy {
  Saxpy(uint32_t grid, uint32_t block);
  void expect_done() const;                  // compares y with the scalar result, bit for bit
  struct alignas(64) Params { int32_t n; int32_t pad; float* y; const float* x; float a; char tail[100]; } params;
  std::vector<float> x, y, y0;
  gw::GwLaunch launch;
};

}  // namespace gwt
