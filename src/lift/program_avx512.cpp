// The block interpreter of program.h with 512-bit vectors.
#include "lift/program_block.h"

namespace gw::lift {
void run_block_avx512(const BlockArgs& p, int64_t first, int64_t stride, int n) { run(p, first, stride, n); }
}  // namespace gw::lift
