#include "shared.h"

__device__ int calls = 100;

__device__ int transform(int x) {
  atomicAdd(&calls, 1);
  return 1000 + 3 * x;
}

static __global__ void negate(int* out, int n) {
  if (threadIdx.x < n) out[threadIdx.x] = -transform(out[threadIdx.x]);
}

void launch_more(int* out, int n) { negate<<<1, 64>>>(out, n); }
