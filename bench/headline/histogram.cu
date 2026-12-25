#define main example_main
#include "../../toolkit/examples/histogram.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("histogram", o.size);
  const int n = int(p.n), block = 256;
  unsigned char* data = on_device<unsigned char>(n);
  unsigned* bins = on_device<unsigned>(256);
  upload(data, p.in[0]);
  const bool shared = o.variant == "shared";
  return run_on_engine(p, o, [&] { touch(data, p.in[0]), MUST(cudaMemset(bins, 0, 256 * sizeof(unsigned))); },
                       [=] { shared ? histogram_shared<<<64, block>>>(data, bins, n) : histogram_global<<<(n + block - 1) / block, block>>>(data, bins, n); }, bins);
}
