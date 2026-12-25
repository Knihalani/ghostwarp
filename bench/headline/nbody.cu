#define main example_main
#include "../../toolkit/examples/nbody.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("nbody", o.size);
  const int n = int(p.n), block = 128, grid = (n + block - 1) / block;
  float4 *position = on_device<float4>(n), *velocity = on_device<float4>(n);
  upload(position, p.in[0]);
  return run_on_engine(p, o, [&] { touch(position, p.in[0]), MUST(cudaMemset(velocity, 0, n * sizeof(float4))); },
                       [=] { accelerate<<<grid, block>>>(position, velocity, n, kTimeStep); }, velocity);
}
