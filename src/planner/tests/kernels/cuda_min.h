// The part of cuda_runtime.h that the kernels here use, so that they compile without a CUDA installation.
#pragma once
#define __global__ __attribute__((global))
#define __device__ __attribute__((device))
#define GW_POSITION(type, sreg)                                                                              \
  struct type {                                                                                              \
    __declspec(property(get = get_x)) int x;                                                                 \
    __declspec(property(get = get_y)) int y;                                                                 \
    __device__ static inline __attribute__((always_inline)) int get_x() { return __nvvm_read_ptx_sreg_##sreg##_x(); } \
    __device__ static inline __attribute__((always_inline)) int get_y() { return __nvvm_read_ptx_sreg_##sreg##_y(); } \
  }
GW_POSITION(gw_tid, tid);
GW_POSITION(gw_ctaid, ctaid);
GW_POSITION(gw_ntid, ntid);
extern const __device__ gw_tid threadIdx;
extern const __device__ gw_ctaid blockIdx;
extern const __device__ gw_ntid blockDim;
__device__ inline float fminf(float a, float b) { return __nvvm_fmin_f(a, b); }
