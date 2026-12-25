#include "dense/simd512.h"
#include "dense/chain_kernel.inc"

namespace gw::dense {
constinit const ChainKernels kChainAvx512 = all_kernels();
}
