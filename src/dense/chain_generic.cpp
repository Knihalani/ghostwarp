#include "dense/simd1.h"
#include "dense/chain_kernel.inc"

namespace gw::dense {
constinit const ChainKernels kChainGeneric = all_kernels();
}
