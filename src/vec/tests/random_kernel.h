// random_kernel.h - random kernels for differential tests. Deterministic: the same seed and features give the same kernel.
//
// Signature of all of them: (ptr in, ptr fin, ptr out, ptr fout, ptr cnt, i32 n, i32 u, float uf). `in` and `fin` have kInputs elements, `out` and `fout` four per
// thread, `cnt` has kCounters and is only added to. The result does not depend on the order of threads, and every barrier is legal: the threads that arrive are at the
// same call site.
#pragma once
#include <cstdint>
#include <string>

#include "base/kernel_info.h"
#include "base/types.h"

namespace gw::vec {

inline constexpr int kInputs = 4096, kCounters = 256, kOutputsPerThread = 4;

struct Features {
  bool gid_only = false;      // position only as a global id: free iteration space
  bool linear_index = false;  // with gid_only: launched along x alone, takes the index apart into row and column
  bool barriers = false;      // barriers, shared memory, reductions
  bool divergent_barriers = false;  // loops in which threads skip barriers by `continue` or leave early
  bool atomics = false;
  bool private_arrays = false;
  bool irreducible = false;   // jumps into loops
  bool warp_ops = false;      // not known to the reference
  bool early_return = true;
  int statements = 7;         // at the top level
};

struct RandomKernel {
  std::string ir;
  KernelInfo info;
};
// The description of a kernel with the signature above.
KernelInfo signature_info(const Features& features);
RandomKernel random_kernel(uint64_t seed, const Features& features);

}  // namespace gw::vec
