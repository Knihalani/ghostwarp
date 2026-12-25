// Two streams that work independently, an event that orders one after the other, timing, pinned memory and a host function in stream order.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

__global__ void fill(float* v, float value, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) v[i] = value + i;
}
__global__ void axpy(float a, const float* x, float* y, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] += a * x[i];
}

struct Seen { float first; const float* where; };

int main() {
  const int n = 100000, block = 128, grid = (n + block - 1) / block;
  float *x, *y, *pinned;
  CUDA(cudaMalloc(&x, n * sizeof(float)));
  CUDA(cudaMalloc(&y, n * sizeof(float)));
  CUDA(cudaMallocHost(&pinned, n * sizeof(float)));

  cudaStream_t producer, consumer;
  cudaEvent_t start, filled, end;
  CUDA(cudaStreamCreate(&producer));
  CUDA(cudaStreamCreateWithFlags(&consumer, cudaStreamNonBlocking));
  CUDA(cudaEventCreate(&start));
  CUDA(cudaEventCreate(&end));
  CUDA(cudaEventCreateWithFlags(&filled, cudaEventDisableTiming));

  CUDA(cudaMemsetAsync(y, 0, n * sizeof(float), consumer));
  CUDA(cudaEventRecord(start, producer));
  fill<<<grid, block, 0, producer>>>(x, 1.0f, n);
  CUDA(cudaEventRecord(filled, producer));
  CUDA(cudaStreamWaitEvent(consumer, filled));  // consumer must not read x earlier
  for (int k = 0; k < 4; k++) axpy<<<grid, block, 0, consumer>>>(0.5f, x, y, n);
  CUDA(cudaMemcpyAsync(pinned, y, n * sizeof(float), cudaMemcpyDeviceToHost, consumer));
  Seen seen{-1, pinned};
  CUDA(cudaLaunchHostFunc(consumer, [](void* p) { static_cast<Seen*>(p)->first = static_cast<Seen*>(p)->where[0]; }, &seen));
  CUDA(cudaEventRecord(end, consumer));
  CUDA(cudaEventSynchronize(end));

  std::vector<float> got(pinned, pinned + n), expected(n);
  for (int i = 0; i < n; i++) expected[i] = 2 * (1.0f + i);
  check_equal("consumer saw the producer", got, expected);
  check("host function ran in order", seen.first == 2.0f);
  CUDA(cudaEventQuery(end));
  CUDA(cudaStreamSynchronize(consumer));
  CUDA(cudaStreamQuery(consumer));
  float ms = -1;
  CUDA(cudaEventElapsedTime(&ms, start, end));
  check("elapsed time is positive", ms > 0);

  CUDA(cudaStreamDestroy(producer));
  CUDA(cudaStreamDestroy(consumer));
  for (cudaEvent_t e : {start, filled, end}) CUDA(cudaEventDestroy(e));
  CUDA(cudaFree(x));
  CUDA(cudaFree(y));
  CUDA(cudaFreeHost(pinned));
  return finish();
}
