// kernels_baseline.cpp - see kernels.h.
#include "prim/kernels.h"

#define GW_PRIM_KERNELS kBaselineKernels
#include "prim/kernels.inl"

#include "base/cpu.h"

namespace gw::prim {
const Kernels& kernels() { return isa() >= Isa::Avx512Base ? kAvx512Kernels : kBaselineKernels; }
}  // namespace gw::prim
