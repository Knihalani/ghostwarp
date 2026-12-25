// A histogram of bytes: with atomics on global memory, and with one private histogram per block in shared memory.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

__global__ void histogram_global(const unsigned char* data, unsigned* bins, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) atomicAdd(&bins[data[i]], 1u);
}

__global__ void histogram_shared(const unsigned char* data, unsigned* bins, int n) {
  __shared__ unsigned local[256];
  for (int b = threadIdx.x; b < 256; b += blockDim.x) local[b] = 0;
  __syncthreads();
  for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) atomicAdd(&local[data[i]], 1u);
  __syncthreads();
  for (int b = threadIdx.x; b < 256; b += blockDim.x) {
    if (local[b]) atomicAdd(&bins[b], local[b]);
  }
}

int main() {
  const int n = 1000003, block = 256;
  std::vector<unsigned char> data(n);
  std::vector<unsigned> expected(256, 0), bins(256);
  unsigned seed = 7;
  for (unsigned char& d : data) {
    seed = seed * 1664525u + 1013904223u;
    d = (unsigned char)((seed >> 24) & (seed >> 16));  // far from uniform
    expected[d]++;
  }
  unsigned char* dd;
  unsigned* db;
  CUDA(cudaMalloc(&dd, n));
  CUDA(cudaMalloc(&db, 256 * sizeof(unsigned)));
  CUDA(cudaMemcpy(dd, data.data(), n, cudaMemcpyHostToDevice));

  CUDA(cudaMemset(db, 0, 256 * sizeof(unsigned)));
  histogram_global<<<(n + block - 1) / block, block>>>(dd, db, n);
  CUDA(cudaMemcpy(bins.data(), db, 256 * sizeof(unsigned), cudaMemcpyDeviceToHost));
  check_equal("histogram_global", bins, expected);

  CUDA(cudaMemset(db, 0, 256 * sizeof(unsigned)));
  histogram_shared<<<64, block>>>(dd, db, n);
  CUDA(cudaMemcpy(bins.data(), db, 256 * sizeof(unsigned), cudaMemcpyDeviceToHost));
  check_equal("histogram_shared", bins, expected);
  CUDA(cudaFree(dd));
  CUDA(cudaFree(db));
  return finish();
}
