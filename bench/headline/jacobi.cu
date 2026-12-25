#define main example_main
#include "../../toolkit/examples/jacobi.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("jacobi", o.size);
  const int nx = p.width, ny = p.height;
  float *a = on_device<float>(size_t(nx) * ny), *b = on_device<float>(size_t(nx) * ny);
  const dim3 block(32, 16), grid(nx / 32, ny / 16);
  auto launch = [=, steps = p.steps] {
    float *from = a, *to = b;
    for (int s = 0; s < steps; s++) {
      jacobi_step<<<grid, block>>>(from, to, nx, ny);
      std::swap(from, to);
    }
  };
  return run_on_engine(p, o, [&] { upload(a, p.in[0]); }, launch, p.steps % 2 ? b : a);
}
