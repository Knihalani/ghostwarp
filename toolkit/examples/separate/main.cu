// Two source files that share device functions and device variables. Build with
//   gwcc -dc main.cu device.cu && gwcc main.o device.o -o separate
#include <vector>

#include "../check.h"
#include "shared.h"

__global__ void apply(int* out) { out[threadIdx.x] = transform(threadIdx.x); }

int main() {
  const int n = 48;
  int* d;
  CUDA(cudaMalloc(&d, n * sizeof(int)));
  apply<<<1, n>>>(d);
  launch_more(d, n);
  std::vector<int> got(n), expected(n);
  CUDA(cudaMemcpy(got.data(), d, n * sizeof(int), cudaMemcpyDeviceToHost));
  for (int i = 0; i < n; i++) expected[i] = -(1000 + 3 * (1000 + 3 * i));
  check_equal("functions across files", got, expected);
  int count = 0;
  CUDA(cudaMemcpyFromSymbol(&count, calls, sizeof count));
  check("variable across files", count == 100 + 2 * n);
  CUDA(cudaFree(d));
  return finish();
}
