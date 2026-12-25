// Matrix multiplication, twice: one thread per element of the result, and the textbook version with tiles in shared memory.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

__global__ void matmul(const float* a, const float* b, float* c, int n) {
  const int row = blockIdx.y * blockDim.y + threadIdx.y;
  const int col = blockIdx.x * blockDim.x + threadIdx.x;
  if (row >= n || col >= n) return;
  float sum = 0;
  for (int k = 0; k < n; k++) sum += a[row * n + k] * b[k * n + col];
  c[row * n + col] = sum;
}

constexpr int kTile = 16;

__global__ void matmul_tiled(const float* a, const float* b, float* c, int n) {
  __shared__ float ta[kTile][kTile], tb[kTile][kTile];
  const int x = threadIdx.x, y = threadIdx.y;
  const int row = blockIdx.y * kTile + y, col = blockIdx.x * kTile + x;
  float sum = 0;
  for (int t = 0; t < n / kTile; t++) {
    ta[y][x] = a[row * n + t * kTile + x];
    tb[y][x] = b[(t * kTile + y) * n + col];
    __syncthreads();
    for (int k = 0; k < kTile; k++) sum += ta[y][k] * tb[k][x];
    __syncthreads();
  }
  c[row * n + col] = sum;
}

int main() {
  const int n = 256;
  const size_t bytes = n * n * sizeof(float);
  std::vector<float> a(n * n), b(n * n), c(n * n);
  // Small integers: every sum is exact, so the results must be equal and not merely close.
  for (int i = 0; i < n * n; i++) {
    a[i] = float(i * 7 % 23 - 11);
    b[i] = float(i * 5 % 19 - 9);
  }
  std::vector<float> expected(n * n, 0.0f);
  for (int i = 0; i < n; i++) {
    for (int k = 0; k < n; k++) {
      for (int j = 0; j < n; j++) expected[i * n + j] += a[i * n + k] * b[k * n + j];
    }
  }

  float *da, *db, *dc;
  CUDA(cudaMalloc(&da, bytes));
  CUDA(cudaMalloc(&db, bytes));
  CUDA(cudaMalloc(&dc, bytes));
  CUDA(cudaMemcpy(da, a.data(), bytes, cudaMemcpyHostToDevice));
  CUDA(cudaMemcpy(db, b.data(), bytes, cudaMemcpyHostToDevice));

  const dim3 block(kTile, kTile), grid(n / kTile, n / kTile);
  matmul<<<grid, block>>>(da, db, dc, n);
  CUDA(cudaMemcpy(c.data(), dc, bytes, cudaMemcpyDeviceToHost));
  check_equal("matmul", c, expected);

  CUDA(cudaMemset(dc, 0, bytes));
  matmul_tiled<<<grid, block>>>(da, db, dc, n);
  CUDA(cudaMemcpy(c.data(), dc, bytes, cudaMemcpyDeviceToHost));
  check_equal("matmul_tiled", c, expected);

  CUDA(cudaFree(da));
  CUDA(cudaFree(db));
  CUDA(cudaFree(dc));
  return finish();
}
