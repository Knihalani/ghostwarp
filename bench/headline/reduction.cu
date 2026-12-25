#define main example_main
#include "../../toolkit/examples/reduction.cu"
#undef main
#include "engine.h"
using namespace headline;

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("reduction", o.size);
  const int n = int(p.n);
  int* in = on_device<int>(n);
  long long* sum = on_device<long long>(1);
  upload(in, p.in[0]);
  return run_on_engine(p, o, [&] { touch(in, p.in[0]), MUST(cudaMemset(sum, 0, sizeof *sum)); }, [=] { reduce<Sum><<<256, 256>>>(in, n, sum); }, sum);
}
