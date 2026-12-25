#include "dense/simd256.h"
#include "dense/chain_kernel.inc"

namespace gw::dense {
constinit const ChainKernels kChainAvx2 = all_kernels();
}
