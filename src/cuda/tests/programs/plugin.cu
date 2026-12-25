// A shared library with CUDA code, for plugin_host.cpp.
#include <cuda_runtime.h>

#include <vector>

__device__ int factor = 3;

__global__ void multiples(int* p, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) p[i] = i * factor;
}
__global__ void raise() { factor++; }

extern "C" int sum_of_multiples(int n) {
  int* d;
  if (cudaMalloc(&d, n * sizeof(int)) != cudaSuccess) return -1;
  raise<<<1, 1>>>();
  multiples<<<(n + 63) / 64, 64>>>(d, n);
  std::vector<int> v(n);
  if (cudaMemcpy(v.data(), d, n * sizeof(int), cudaMemcpyDeviceToHost) != cudaSuccess || cudaFree(d) != cudaSuccess) return -1;
  int sum = 0;
  for (int x : v) sum += x;
  return sum;
}
