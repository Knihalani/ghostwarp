#define main example_main
#include "../../toolkit/examples/bitonic_sort.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("sort", o.size);
  const int n = int(p.n), block = 256;
  unsigned* v = on_device<unsigned>(n);
  auto launch = [=] {
    for (int length = 2; length <= n; length *= 2) {
      for (int distance = length / 2; distance > 0; distance /= 2) compare_and_swap<<<n / block, block>>>(v, distance, length);
    }
  };
  return run_on_engine(p, o, [&] { upload(v, p.in[0]); }, launch, v);
}
