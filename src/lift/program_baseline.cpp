// The block interpreter of program.h for the baseline.
#include "lift/program_block.h"

namespace gw::lift {
void run_block_baseline(const BlockArgs& p, int64_t first, int64_t stride, int n) { run(p, first, stride, n); }
}  // namespace gw::lift
