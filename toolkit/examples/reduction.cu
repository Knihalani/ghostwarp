// Sum and maximum: warps combine their values with shuffles, blocks in shared memory, the grid with one atomic per block.
#include <cuda_runtime.h>

#include <algorithm>
#include <vector>

#include "check.h"

struct Sum {
  using Type = long long;
  __device__ static Type identity() { return 0; }
  __device__ static Type combine(Type a, Type b) { return a + b; }
  __device__ static void publish(Type* to, Type v) { atomicAdd(to, v); }
};
struct Max {
  using Type = int;
  __device__ static Type identity() { return -2147483647 - 1; }
  __device__ static Type combine(Type a, Type b) { return a > b ? a : b; }
  __device__ static void publish(Type* to, Type v) { atomicMax(to, v); }
};

template <class Op>
__global__ void reduce(const int* in, int n, typename Op::Type* out) {
  using T = typename Op::Type;
  __shared__ T of_warp[32];
  T v = Op::identity();
  for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) v = Op::combine(v, in[i]);
  const int lane = threadIdx.x % 32, warp = threadIdx.x / 32, warps = blockDim.x / 32;
  for (int d = 16; d > 0; d /= 2) v = Op::combine(v, __shfl_down_sync(0xffffffff, v, d));
  if (lane == 0) of_warp[warp] = v;
  __syncthreads();
  if (threadIdx.x == 0) {
    for (int w = 1; w < warps; w++) v = Op::combine(v, of_warp[w]);
    Op::publish(out, v);
  }
}

int main() {
  const int n = 777777;
  std::vector<int> data(n);
  unsigned seed = 11;
  for (int& d : data) d = int((seed = seed * 1664525u + 1013904223u) >> 4) - (1 << 27);
  long long sum = 0;
  int most = data[0];
  for (int d : data) sum += d, most = std::max(most, d);

  int* in;
  long long* dsum;
  int* dmax;
  const int smallest = -2147483647 - 1;
  CUDA(cudaMalloc(&in, n * sizeof(int)));
  CUDA(cudaMalloc(&dsum, sizeof(long long)));
  CUDA(cudaMalloc(&dmax, sizeof(int)));
  CUDA(cudaMemcpy(in, data.data(), n * sizeof(int), cudaMemcpyHostToDevice));
  CUDA(cudaMemset(dsum, 0, sizeof(long long)));
  CUDA(cudaMemcpy(dmax, &smallest, sizeof(int), cudaMemcpyHostToDevice));
  reduce<Sum><<<16, 256>>>(in, n, dsum);
  reduce<Max><<<16, 256>>>(in, n, dmax);
  std::vector<long long> got(2);
  int m;
  CUDA(cudaMemcpy(&got[0], dsum, sizeof(long long), cudaMemcpyDeviceToHost));
  CUDA(cudaMemcpy(&m, dmax, sizeof(int), cudaMemcpyDeviceToHost));
  got[1] = m;
  check_equal("sum and maximum", got, {sum, (long long)most});
  CUDA(cudaFree(in));
  CUDA(cudaFree(dsum));
  CUDA(cudaFree(dmax));
  return finish();
}
