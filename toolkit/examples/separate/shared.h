#pragma once
#include <cuda_runtime.h>

extern __device__ int calls;          // defined in device.cu
__device__ int transform(int x);      // defined in device.cu
void launch_more(int* out, int n);    // a host function in device.cu that launches a kernel
