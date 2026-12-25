// Calls and intrinsics that tutorials use and no other test covers: device properties, 3-D copies, callbacks, elapsed time, advice for managed memory,
// new and delete in kernels, launches that are refused.
#include <cuda.h>
#include <cuda_runtime.h>

#include <cassert>
#include <vector>

#include "check.h"

__global__ __launch_bounds__(256) void intrinsics(int* out, double* sums, int n) {
  const unsigned i = blockIdx.x * blockDim.x + threadIdx.x;
  assert(blockDim.x == 256);
  if (i >= n) return;
  out[i] = __mul24(i, 3) + __sad(i, 7, 1);
  __threadfence();
  atomicAdd(&sums[0], double(out[i]));
  atomicAdd(reinterpret_cast<float*>(&sums[1]), 1.0f);
}

struct Node {
  int value;
  Node* next;
};
__global__ void new_and_delete(int* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  Node* head = nullptr;
  for (int k = 0; k < i % 10; k++) head = new Node{k * i, head};
  int sum = 0;
  while (head) {
    sum += head->value;
    Node* next = head->next;
    delete head;
    head = next;
  }
  int* a = new int[5];
  for (int k = 0; k < 5; k++) a[k] = k;
  out[i] = sum + a[i % 5];
  delete[] a;
}

void CUDART_CB stream_callback(cudaStream_t, cudaError_t status, void* p) { *static_cast<int*>(p) += status == cudaSuccess ? 1 : 1000; }
void CUDART_CB host_function(void* p) { *static_cast<int*>(p) *= 10; }

int main() {
  const int n = 1000;
  cudaDeviceProp properties;
  CUDA(cudaGetDeviceProperties(&properties, 0));
  size_t free_bytes, total_bytes;
  CUDA(cudaMemGetInfo(&free_bytes, &total_bytes));
  check("device properties", properties.maxThreadsPerBlock == 1024 && properties.totalGlobalMem > 0 && free_bytes <= total_bytes);

  int* out;
  double* sums;
  CUDA(cudaMalloc(&out, n * sizeof(int)));
  CUDA(cudaMalloc(&sums, 2 * sizeof(double)));
  CUDA(cudaMemset(sums, 0, 2 * sizeof(double)));
  cudaEvent_t before, after;
  cudaStream_t stream;
  CUDA(cudaEventCreate(&before));
  CUDA(cudaEventCreate(&after, cudaEventDefault));
  CUDA(cudaStreamCreate(&stream));
  CUDA(cudaEventRecord(before, stream));
  int calls = 0;
  for (int i = 0; i < 2; i++) intrinsics<<<4, 256, 0, stream>>>(out, sums, n);
  CUDA(cudaStreamAddCallback(stream, stream_callback, &calls, 0));
  CUDA(cudaLaunchHostFunc(stream, host_function, &calls));
  CUDA(cudaEventRecord(after, stream));
  CUDA(cudaEventSynchronize(after));
  float milliseconds = 0;
  CUDA(cudaEventElapsedTime(&milliseconds, before, after));
  check("callbacks in order", calls == 10);
  check("elapsed time", milliseconds > 0);
  double sum = 0, expected = 0;
  float count = 0;
  CUDA(cudaMemcpy(&sum, sums, sizeof sum, cudaMemcpyDeviceToHost));
  CUDA(cudaMemcpy(&count, sums + 1, sizeof count, cudaMemcpyDeviceToHost));
  for (int i = 0; i < n; i++) expected += 2 * (3 * i + (i > 7 ? i - 7 : 7 - i) + 1);
  check("intrinsics", sum == expected && count == 2 * n);

  std::vector<int> v(n);
  for (int round = 0; round < 3; round++) new_and_delete<<<8, 125>>>(out, n);
  CUDA(cudaMemcpy(v.data(), out, n * sizeof(int), cudaMemcpyDeviceToHost));
  int wrong = 0;
  for (int i = 0; i < n; i++) wrong += v[i] != (i % 10) * (i % 10 - 1) / 2 * i + i % 5;
  check("new and delete", wrong == 0);

  std::vector<int> cube(200), back(200);
  for (int i = 0; i < 200; i++) cube[i] = i * i;
  const cudaExtent extent = make_cudaExtent(10 * sizeof(int), 5, 4);
  cudaPitchedPtr box;
  CUDA(cudaMalloc3D(&box, extent));
  cudaMemcpy3DParms copy = {};
  copy.extent = extent;
  copy.srcPtr = make_cudaPitchedPtr(cube.data(), 10 * sizeof(int), 10, 5), copy.dstPtr = box, copy.kind = cudaMemcpyHostToDevice;
  CUDA(cudaMemcpy3D(&copy));
  copy.srcPtr = box, copy.dstPtr = make_cudaPitchedPtr(back.data(), 10 * sizeof(int), 10, 5), copy.kind = cudaMemcpyDeviceToHost;
  copy.srcPos = make_cudaPos(0, 0, 0);
  CUDA(cudaMemcpy3D(&copy));
  check_equal("3-D copies", back, cube);

  int* managed;
  CUDA(cudaMallocManaged(&managed, n * sizeof(int)));
  CUDA(cudaMemAdvise(managed, n * sizeof(int), cudaMemAdviseSetReadMostly, 0));
  CUDA(cudaMemPrefetchAsync(managed, n * sizeof(int), 0, stream));
  float* pitched;  // T**, as cudaMalloc takes it
  size_t pitch;
  CUDA(cudaMallocPitch(&pitched, &pitch, 10, 10));
  check("pitch", pitch >= 10);

  const int nothing = 0;
  new_and_delete<<<nothing, 32>>>(out, n);
  check("empty grid", cudaGetLastError() == cudaErrorInvalidConfiguration);
  new_and_delete<<<1, 2048>>>(out, n);
  check("block too large", cudaGetLastError() == cudaErrorInvalidConfiguration);
  CUDA(cudaGetLastError());
  void* huge = nullptr;
  check("too much memory", cudaMalloc(&huge, size_t(1) << 50) == cudaErrorMemoryAllocation);
  CUDA(cudaStreamDestroy(stream));
  CUDA(cudaEventDestroy(before));
  CUDA(cudaEventDestroy(after));
  for (void* p : {static_cast<void*>(out), static_cast<void*>(sums), box.ptr, static_cast<void*>(pitched), static_cast<void*>(managed)}) CUDA(cudaFree(p));
  cudaGetLastError();  // of the refused allocation
  return finish();
}
