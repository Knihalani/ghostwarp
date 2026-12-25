#define main example_main
#include "../../toolkit/examples/scan.cu"
#undef main
#include "engine.h"
using namespace headline;

// The example has two levels: blocks, and one block with their sums. Here the sums of the blocks may need several blocks, so there is a third level.
int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("scan", o.size);
  const int n = int(p.n), blocks = n / kItems, groups = blocks / kItems;
  if (n % (kItems * kItems) || groups > kItems) fail("scan: the size must be a multiple of 2^18, at most 2^27");
  int *in = on_device<int>(n), *out = on_device<int>(n), *sums = on_device<int>(blocks), *starts = on_device<int>(blocks);
  int *group_sums = on_device<int>(kItems), *group_starts = on_device<int>(kItems);
  upload(in, p.in[0]);
  MUST(cudaMemset(group_sums, 0, kItems * sizeof(int)));
  auto launch = [=] {
    scan_blocks<<<blocks, kBlock>>>(in, out, sums);
    scan_blocks<<<groups, kBlock>>>(sums, starts, group_sums);
    if (groups > 1) {
      scan_blocks<<<1, kBlock>>>(group_sums, group_starts, nullptr);
      add_block_offsets<<<blocks / kBlock, kBlock>>>(starts, group_starts);
    }
    add_block_offsets<<<n / kBlock, kBlock>>>(out, starts);
  };
  return run_on_engine(p, o, [&] { touch(in, p.in[0]); }, launch, out);
}
