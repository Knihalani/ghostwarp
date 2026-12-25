// asmkern.h - hot kernels whose instruction order was found by measurement (gen/search.py) instead of a compiler's scheduling model.
//
//   const auto& K = gw::asmkern::kernels();
//   if (K.star_jacobi) K.star_jacobi(&row, n);
//
// Signatures and memory contracts are in kernel_abi.h. Every kernel but gemm_i8x6 exists twice: as assembly (S/*.S, generated) and as intrinsics (incumbent.cpp).
// Both give the same bits, which tests/asmkern_test.cpp checks against plain C++ (reference.h). kernels() holds, entry by entry, the faster one of the two
// as measured in the L1 cache on Emerald Rapids (family 6, model 207); gen/tuned.json has the figures.
//
// Where it pays, measured in whole callers with 4 threads: small matrix products and elementary functions while the arrays fit into L2 (beyond, memory limits both
// versions equally), radix_pairs.h in the buckets of a sort, gemm_i8x6 in an fp32 GEMM. The stencil rows are 6% faster alone, but a time-tiled sweep showed no gain.
#pragma once
#include "kernel_abi.h"

namespace gw::asmkern {

struct Kernels {                                       // null: this CPU lacks the instructions
  gwa_gemm_fn sgemm_14x32 = nullptr, dgemm_14x16 = nullptr;
  gwa_star_fn star_jacobi = nullptr, star_heat5 = nullptr;
  gwa_life_fn life_b3s23 = nullptr;
  gwa_scatter_pack_fn scatter_pack = nullptr;
  gwa_scatter_kv_fn scatter_kv = nullptr;
  gwa_scatter_unpack_fn scatter_unpack = nullptr;
  gwa_scatter_keys_fn scatter_keys = nullptr;
  gwa_map_fn exp_f32 = nullptr, log_f32 = nullptr, sin_f32 = nullptr;
  gwa_smm_fn smm_f32[17] = {}, smm_f64[9] = {};        // by matrix size
  gwa_i8x6_fn gemm_i8x6 = nullptr;                     // AMX; only in intrinsics (gemm_i8x6.cpp), whose machine code left nothing to improve
};

const Kernels& kernels();                              // use this
const Kernels& assembled();                            // for tests and benchmarks: only assembly
const Kernels& compiled();                             // only intrinsics

}  // namespace gw::asmkern
