// Device, constant and managed variables, printf from a kernel, and how errors are reported.
#include <cuda_runtime.h>

#include <cstring>
#include <vector>

#include "check.h"

__constant__ float coefficients[4];
__device__ int counter = 41;
__managed__ int total = 5;
static __device__ const int table[5] = {2, 3, 5, 7, 11};

__global__ void use_variables(float* out) {
  const int i = threadIdx.x;
  out[i] = coefficients[i % 4] + table[i % 5];
  atomicAdd(&counter, 1);
  atomicAdd(&total, i);
}
__global__ void hello() {
  if (threadIdx.x == 0) printf("hello from block %d of %d, pi is about %.3f\n", blockIdx.x, gridDim.x, 3.14159);
}

int main() {
  const int n = 40;
  float* d;
  CUDA(cudaMalloc(&d, n * sizeof(float)));
  std::vector<float> got(n), expected(n);
  // The second launch must see the new constants, and the first one the old.
  for (int round = 0; round < 2; round++) {
    const float c[4] = {1.5f + round, 2.5f, 3.5f, 4.5f};
    CUDA(cudaMemcpyToSymbol(coefficients, c, sizeof c));
    use_variables<<<1, n>>>(d);
    CUDA(cudaMemcpy(got.data(), d, n * sizeof(float), cudaMemcpyDeviceToHost));
    const int primes[5] = {2, 3, 5, 7, 11};
    for (int i = 0; i < n; i++) expected[i] = c[i % 4] + primes[i % 5];
    check_equal(round ? "changed constants" : "constants and tables", got, expected);
  }
  int count = 0;
  CUDA(cudaMemcpyFromSymbol(&count, counter, sizeof count));
  check("counter", count == 41 + 2 * n);
  CUDA(cudaDeviceSynchronize());
  check("managed variable", total == 5 + n * (n - 1));
  total = 0;
  use_variables<<<1, n>>>(d);
  CUDA(cudaDeviceSynchronize());
  check("written by the host", total == n * (n - 1) / 2);
  size_t bytes = 0;
  CUDA(cudaGetSymbolSize(&bytes, coefficients));
  check("symbol size", bytes == sizeof(float) * 4);
  hello<<<2, 32>>>();
  CUDA(cudaDeviceSynchronize());

  // Errors: returned by the call, kept for cudaGetLastError, then gone.
  int not_registered = 0;
  check("unknown symbol", cudaMemcpyToSymbol((const void*)&not_registered, &count, 4) == cudaErrorInvalidSymbol);
  check("last error", cudaGetLastError() == cudaErrorInvalidSymbol && cudaGetLastError() == cudaSuccess);
  hello<<<0, 32>>>();
  check("empty grid", cudaGetLastError() == cudaErrorInvalidConfiguration);
  check("wrong device", cudaSetDevice(1) == cudaErrorInvalidDevice && !std::strcmp(cudaGetErrorName(cudaErrorInvalidDevice), "cudaErrorInvalidDevice"));
  check("error text", !std::strcmp(cudaGetErrorString(cudaErrorInvalidDevice), "invalid device"));
  cudaGetLastError();
  CUDA(cudaFree(d));
  return finish();
}
