// What a launch costs. Variants: empty (a kernel without a body), small (256 threads, one float each); each alone with a synchronisation, or 1000 in a row
// with one synchronisation at the end. Times are per launch. --size is the number of launches per synchronisation.
#include "engine.h"
using namespace headline;

__global__ void empty() {}
__global__ void small(float* y, float a) { y[threadIdx.x] = y[threadIdx.x] * a + 1.0f; }

int main(int argc, char** argv) {
  const Options o(argc, argv);
  const bool is_small = o.variant == "small";
  float* y = on_device<float>(256);
  MUST(cudaMemset(y, 0, 256 * sizeof(float)));
  synchronize();
  long total = 0;
  auto batch = [&] {
    for (long i = 0; i < o.size; i++) is_small ? small<<<1, 256>>>(y, 0.5f) : empty<<<1, 256>>>();
    synchronize();
    total += o.size;
  };
  Timing t;
  double start = now();
  batch();
  t.first = now() - start;
  for (double end = now() + o.seconds; now() < end;) batch();
  settle();
  for (int i = 0; i < 100; i++) batch();
  settle();
  const long repeat = 1 + 2000 / o.size;  // a sample is long enough for the clock
  for (double end = now() + o.seconds; now() < end;) {
    start = now();
    for (long i = 0; i < repeat; i++) batch();
    t.samples.push_back((now() - start) / double(repeat * o.size));
  }
  // y -> y / 2 + 1, starting at 0: 2 - 2^(1 - launches) exactly, which is 2 after 25 launches.
  float got[256];
  MUST(cudaMemcpy(got, y, sizeof got, cudaMemcpyDeviceToHost));
  float want = 0;
  for (long i = 0; is_small && i < total && i < 100; i++) want = want * 0.5f + 1.0f;
  for (float g : got)
    if (g != want) fail("launch: wrong result");
  std::printf("{");
  print_samples(t);
  std::printf(", \"error\": 0, \"same_bits\": true%s}\n", describe({}).c_str());
  return 0;
}
