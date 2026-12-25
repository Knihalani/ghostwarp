#define main example_main
#include "../../toolkit/examples/mandelbrot.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("mandelbrot", o.size);
  const int w = p.width, h = p.height;
  int* image = on_device<int>(size_t(w) * h);
  const dim3 grid((w + 15) / 16, (h + 15) / 16), block(16, 16);
  return run_on_engine(p, o, [=] { MUST(cudaMemset(image, 0, size_t(w) * h * sizeof(int))); }, [=] { mandelbrot<<<grid, block>>>(image, w, h, kMandelbrotLimit); }, image);
}
