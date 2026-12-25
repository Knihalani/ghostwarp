// cuda_driver.h - turns a generated kernel source into a complete CUDA program with a host side, for cuda_program.py. cuda_shim.h includes it when
// FUZZ_WHOLE_PROGRAM is defined. The program is linked with cuda_driver.cpp, which runs a launch specification through libcudart:
//
//     program SPEC DUMP
#pragma once
#include <cuda_runtime.h>

#include "parameters.h"

using LaunchFunction = void (*)(dim3 grid, dim3 block, size_t dynamic_shared, cudaStream_t, const unsigned char* parameters);

struct RegisterKernel {
  RegisterKernel(const char* name, LaunchFunction);
};
struct RegisterVariable {
  RegisterVariable(const char* name, const void* symbol, size_t bytes);
};

#if defined(__CUDA__) && !defined(__CUDA_ARCH__)  // the host's half of a kernel source
template <auto kKernel>
struct Launcher;
template <class... A, void (*kKernel)(A...)>
struct Launcher<kKernel> {
  static void launch(dim3 grid, dim3 block, size_t dynamic_shared, cudaStream_t stream, const unsigned char* at) {
    struct Call {
      Call(dim3 grid, dim3 block, size_t dynamic_shared, cudaStream_t stream, A... a) { kKernel<<<grid, block, dynamic_shared, stream>>>(a...); }
    } call{grid, block, dynamic_shared, stream, next_parameter<A>(at)...};  // braces fix the order of evaluation
    (void)call;
  }
};
#define EXPORT(kernel) static RegisterKernel register_##kernel(#kernel, Launcher<kernel>::launch);
#define VARIABLE(name) static RegisterVariable register_##name(#name, (const void*)&name, sizeof(name));
#elif defined(__CUDA__)
#define EXPORT(kernel)
#define VARIABLE(name)
#endif
