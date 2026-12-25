#define main example_main
#include "../../toolkit/examples/matmul.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("matmul", o.size);
  const int n = int(p.n);
  float *a = on_device<float>(size_t(n) * n), *b = on_device<float>(size_t(n) * n), *c = on_device<float>(size_t(n) * n);
  upload(a, p.in[0]), upload(b, p.in[1]);
  const dim3 block(kTile, kTile), grid(n / kTile, n / kTile);
  const bool tiled = o.variant == "tiled";
  return run_on_engine(p, o, [&] { touch(a, p.in[0]); },
                       [=] { tiled ? matmul_tiled<<<grid, block>>>(a, b, c, n) : matmul<<<grid, block>>>(a, b, c, n); }, c);
}
