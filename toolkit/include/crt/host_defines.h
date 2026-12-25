#ifndef __HOST_DEFINES_H__
#define __HOST_DEFINES_H__
/* CUDA function/variable qualifiers as clang attributes. */
#if defined(__CUDA__) || defined(__CUDACC__)
#define __host__ __attribute__((host))
#define __device__ __attribute__((device))
#define __global__ __attribute__((global))
#define __shared__ __attribute__((shared))
#define __constant__ __attribute__((constant))
/* clang 18 has no managed variables for NVPTX. Device variables live in their host shadow, so host and device share them anyway. What the runtime
 * must know is that the host may read this one directly: cuda_runtime.h tells it where the section is. */
#if defined(__CUDA_ARCH__)
#define __managed__ __attribute__((device))
#else
#define __managed__ __attribute__((device)) __attribute__((section("gw_managed")))
#endif
#else
#define __host__
#define __device__
#define __global__
#define __shared__
#define __constant__
#define __managed__
#endif
#define __no_return__ __attribute__((noreturn))
/* __noinline__ must NOT be a macro: libstdc++ spells __attribute__((__noinline__)); clang has it as a keyword in CUDA mode */
#define __forceinline__ __inline__ __attribute__((always_inline))
#define __inline_hint__
#define __align__(n) __attribute__((aligned(n)))
#define __maxnreg__(n)
#define __launch_bounds__(...) __attribute__((launch_bounds(__VA_ARGS__)))
#define __thread__ __thread
#define __import__
#define __export__
#define __cdecl
#define __annotate__(a) __attribute__((a))
#define __location__(a) __annotate__(a)
#define CUDARTAPI
#define CUDARTAPI_CDECL
#define __device_builtin__
#define __device_builtin_texture_type__
#define __device_builtin_surface_type__
#define __cudart_builtin__
#define __specialization_static static
#ifndef __grid_constant__
#define __grid_constant__
#endif
#endif
