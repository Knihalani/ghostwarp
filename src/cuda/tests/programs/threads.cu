// Several host threads, each with its own stream and memory, launching at the same time. The process then ends with a launch still pending.
#include <cuda_runtime.h>

#include <atomic>
#include <thread>
#include <vector>

#include "check.h"

__global__ void step(unsigned* p, int n, unsigned a) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) p[i] = p[i] * 3 + a + i;
}

int main() {
  const int n = 500, rounds = 1000;
  std::atomic<int> wrong{0};
  std::vector<std::thread> threads;
  for (unsigned t = 0; t < 6; t++) {
    threads.emplace_back([&wrong, t] {
      unsigned* d;
      cudaStream_t s;
      CUDA(cudaMalloc(&d, n * sizeof(unsigned)));
      CUDA(cudaStreamCreate(&s));
      CUDA(cudaMemsetAsync(d, 0, n * sizeof(unsigned), s));
      std::vector<unsigned> expected(n, 0), got(n);
      for (int r = 0; r < rounds; r++) {
        step<<<8, 64, 0, s>>>(d, n, t + r);
        for (int i = 0; i < n; i++) expected[i] = expected[i] * 3 + t + r + i;
      }
      CUDA(cudaMemcpyAsync(got.data(), d, n * sizeof(unsigned), cudaMemcpyDeviceToHost, s));
      CUDA(cudaStreamSynchronize(s));
      wrong += got != expected;
      CUDA(cudaStreamDestroy(s));
      CUDA(cudaFree(d));
    });
  }
  for (std::thread& t : threads) t.join();
  check("six host threads", wrong == 0);
  const int result = finish();
  unsigned* d;
  CUDA(cudaMalloc(&d, n * sizeof(unsigned)));
  step<<<8, 64>>>(d, n, 1);  // nobody waits for this one
  return result;
}
