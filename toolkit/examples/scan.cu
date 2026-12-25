// Exclusive prefix sums after Blelloch: a tree in shared memory, with a barrier between its levels. Blocks first, then the sums of the blocks, then
// both together.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

constexpr int kBlock = 256;       // threads
constexpr int kItems = 2 * kBlock;  // elements per block

// out: prefix sums within each block of kItems elements. totals: the sum of each block.
__global__ void scan_blocks(const int* in, int* out, int* totals) {
  __shared__ int s[kItems];
  const int t = threadIdx.x, base = blockIdx.x * kItems;
  s[2 * t] = in[base + 2 * t];
  s[2 * t + 1] = in[base + 2 * t + 1];
  const int last = in[base + kItems - 1];
  int stride = 1;
  for (int m = kItems / 2; m > 0; m /= 2) {
    __syncthreads();
    if (t < m) s[stride * (2 * t + 2) - 1] += s[stride * (2 * t + 1) - 1];
    stride *= 2;
  }
  __syncthreads();
  if (t == 0) s[kItems - 1] = 0;
  for (int m = 1; m < kItems; m *= 2) {
    stride /= 2;
    __syncthreads();
    if (t < m) {
      const int left = stride * (2 * t + 1) - 1, right = stride * (2 * t + 2) - 1;
      const int x = s[left];
      s[left] = s[right];
      s[right] += x;
    }
  }
  __syncthreads();
  out[base + 2 * t] = s[2 * t];
  out[base + 2 * t + 1] = s[2 * t + 1];
  if (t == 0 && totals) totals[blockIdx.x] = s[kItems - 1] + last;
}

__global__ void add_block_offsets(int* out, const int* offsets) {
  out[blockIdx.x * blockDim.x + threadIdx.x] += offsets[blockIdx.x * blockDim.x / kItems];
}

int main() {
  const int blocks = kItems, n = blocks * kItems;
  std::vector<int> in(n), expected(n), got(n);
  int sum = 0;
  for (int i = 0; i < n; i++) {
    in[i] = (i * 37) % 101 - 40;
    expected[i] = sum;
    sum += in[i];
  }
  int *din, *dout, *totals, *offsets;
  CUDA(cudaMalloc(&din, n * sizeof(int)));
  CUDA(cudaMalloc(&dout, n * sizeof(int)));
  CUDA(cudaMalloc(&totals, blocks * sizeof(int)));
  CUDA(cudaMalloc(&offsets, blocks * sizeof(int)));
  CUDA(cudaMemcpy(din, in.data(), n * sizeof(int), cudaMemcpyHostToDevice));
  scan_blocks<<<blocks, kBlock>>>(din, dout, totals);
  scan_blocks<<<1, kBlock>>>(totals, offsets, nullptr);
  add_block_offsets<<<n / kBlock, kBlock>>>(dout, offsets);
  CUDA(cudaMemcpy(got.data(), dout, n * sizeof(int), cudaMemcpyDeviceToHost));
  check_equal("prefix sums", got, expected);
  for (int* p : {din, dout, totals, offsets}) CUDA(cudaFree(p));
  return finish();
}
