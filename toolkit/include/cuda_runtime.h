#ifndef __CUDA_RUNTIME_H__
#define __CUDA_RUNTIME_H__
#include "crt/host_config.h"
#include "builtin_types.h"
#include "channel_descriptor.h"
#include "cuda_runtime_api.h"
#include "driver_functions.h"
#include "vector_functions.h"
#if defined(__CUDA__)
/* new and delete in kernels: clang defines them in its own <new>, by malloc and free, which it declares later than this */
extern "C" __device__ void *malloc(size_t) __attribute__((nothrow, malloc));
extern "C" __device__ void free(void *) __attribute__((nothrow));
#include <new>
#include "gw_minmax.h"
#endif
#if defined(__cplusplus)
#define __GW_T       \
  template <class T> \
  static __inline__ __host__ cudaError_t
template <class T>
static __inline__ __host__ cudaError_t cudaLaunchKernel(T *f, dim3 g, dim3 b, void **a, size_t sm = 0, cudaStream_t s = 0) {
  return ::cudaLaunchKernel((const void *)f, g, b, a, sm, s);
}
template <class T>
static __inline__ __host__ cudaError_t cudaLaunch(T *f) {
  return ::cudaLaunch((const void *)f);
}
template <class T>
static __inline__ __host__ cudaError_t cudaSetupArgument(T arg, size_t offset) {
  return ::cudaSetupArgument((const void *)&arg, sizeof(T), offset);
}
template <class T>
static __inline__ __host__ cudaError_t cudaFuncGetAttributes(struct cudaFuncAttributes *a, T *f) {
  return ::cudaFuncGetAttributes(a, (const void *)f);
}
template <class T>
static __inline__ __host__ cudaError_t cudaFuncSetAttribute(T *f, enum cudaFuncAttribute a, int v) {
  return ::cudaFuncSetAttribute((const void *)f, a, v);
}
template <class T>
static __inline__ __host__ cudaError_t cudaFuncSetCacheConfig(T *f, enum cudaFuncCache c) {
  return ::cudaFuncSetCacheConfig((const void *)f, c);
}
template <class T>
static __inline__ __host__ cudaError_t cudaOccupancyMaxPotentialBlockSize(int *g, int *b, T *f, size_t dyn = 0, int lim = 0) {
  return ::cudaOccupancyMaxPotentialBlockSize(g, b, (const void *)f, dyn, lim);
}
template <class T>
static __inline__ __host__ cudaError_t cudaOccupancyMaxActiveBlocksPerMultiprocessor(int *n, T *f, int b, size_t dyn) {
  return ::cudaOccupancyMaxActiveBlocksPerMultiprocessor(n, (const void *)f, b, dyn);
}
__GW_T cudaMalloc(T **p, size_t n) { return ::cudaMalloc((void **)p, n); }
__GW_T cudaGetSymbolAddress(void **p, const T &v) { return ::cudaGetSymbolAddress(p, (const void *)&v); }
__GW_T cudaGetSymbolSize(size_t *n, const T &v) { return ::cudaGetSymbolSize(n, (const void *)&v); }
__GW_T cudaMemcpyToSymbol(const T &v, const void *src, size_t n, size_t off = 0, enum cudaMemcpyKind k = cudaMemcpyHostToDevice) {
  return ::cudaMemcpyToSymbol((const void *)&v, src, n, off, k);
}
__GW_T cudaMemcpyFromSymbol(void *dst, const T &v, size_t n, size_t off = 0, enum cudaMemcpyKind k = cudaMemcpyDeviceToHost) {
  return ::cudaMemcpyFromSymbol(dst, (const void *)&v, n, off, k);
}
__GW_T cudaMemcpyToSymbolAsync(const T &v, const void *src, size_t n, size_t off = 0, enum cudaMemcpyKind k = cudaMemcpyHostToDevice,
                               cudaStream_t s = 0) {
  return ::cudaMemcpyToSymbolAsync((const void *)&v, src, n, off, k, s);
}
__GW_T cudaMallocHost(T **p, size_t n, unsigned flags = 0) { return ::cudaHostAlloc((void **)(void *)p, n, flags); }
__GW_T cudaHostAlloc(T **p, size_t n, unsigned flags) { return ::cudaHostAlloc((void **)(void *)p, n, flags); }
__GW_T cudaMallocManaged(T **p, size_t n, unsigned flags = cudaMemAttachGlobal) { return ::cudaMallocManaged((void **)(void *)p, n, flags); }
__GW_T cudaMallocAsync(T **p, size_t n, cudaStream_t s) { return ::cudaMallocAsync((void **)(void *)p, n, s); }
__GW_T cudaMallocPitch(T **p, size_t *pitch, size_t width, size_t height) { return ::cudaMallocPitch((void **)(void *)p, pitch, width, height); }
static __inline__ __host__ cudaError_t cudaEventCreate(cudaEvent_t *event, unsigned flags) { return ::cudaEventCreateWithFlags(event, flags); }
#undef __GW_T
#if defined(__CUDA__) && !defined(__CUDA_ARCH__)
/* Runs before the constructors that register this object's variables. The symbols are null if the program has no managed variable. */
extern "C" void __gwRegisterManagedSection(const void *begin, const void *end);
extern "C" __attribute__((weak, visibility("hidden"))) const char __start_gw_managed[], __stop_gw_managed[];
__attribute__((constructor(101))) static void __gw_register_managed_section() {
  if (__start_gw_managed) __gwRegisterManagedSection(__start_gw_managed, __stop_gw_managed);
}
#endif
#endif
#endif
