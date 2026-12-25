// Bitonic sort: log2(n) * (log2(n) + 1) / 2 launches, each compares and swaps disjoint pairs.
#include <cuda_runtime.h>

#include <algorithm>
#include <vector>

#include "check.h"

__global__ void compare_and_swap(unsigned* v, int distance, int length) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x, partner = i ^ distance;
  if (partner <= i) return;
  const bool ascending = (i & length) == 0;
  const unsigned a = v[i], b = v[partner];
  if ((a > b) == ascending) {
    v[i] = b;
    v[partner] = a;
  }
}

int main() {
  const int n = 1 << 15, block = 256;
  std::vector<unsigned> data(n);
  unsigned seed = 3;
  for (unsigned& d : data) d = (seed = seed * 1664525u + 1013904223u) >> 3;
  std::vector<unsigned> expected = data;
  std::sort(expected.begin(), expected.end());

  unsigned* v;
  CUDA(cudaMalloc(&v, n * sizeof(unsigned)));
  CUDA(cudaMemcpy(v, data.data(), n * sizeof(unsigned), cudaMemcpyHostToDevice));
  for (int length = 2; length <= n; length *= 2) {
    for (int distance = length / 2; distance > 0; distance /= 2) compare_and_swap<<<n / block, block>>>(v, distance, length);
  }
  CUDA(cudaMemcpy(data.data(), v, n * sizeof(unsigned), cudaMemcpyDeviceToHost));
  check_equal("sorted", data, expected);
  CUDA(cudaFree(v));
  return finish();
}
