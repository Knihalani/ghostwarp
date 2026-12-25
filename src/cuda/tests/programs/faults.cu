// What a program sees when a kernel touches unmapped memory or fails an assertion: the error at the next synchronising call and at every one after it,
// until a reset. Then the device works again. Once with cold kernels and once after enough launches for every fast path.
#include <cuda_runtime.h>

#include <cassert>
#include <vector>

#include "check.h"

__global__ void write(int* p) { p[threadIdx.x] = 7; }
__global__ void write_checked(int* p) {
  assert(p != nullptr && "needs memory");
  p[threadIdx.x] = 7;
}

int main() {
  const int n = 16;
  int* d;
  CUDA(cudaMalloc(&d, n * sizeof(int)));
  for (int warm = 0; warm < 2; warm++) {
    for (int i = 0; warm && i < 500; i++) {
      write<<<1, n>>>(d);
      CUDA(cudaDeviceSynchronize());
    }
    write<<<1, n>>>(reinterpret_cast<int*>(16));
    check("illegal address", cudaDeviceSynchronize() == cudaErrorIllegalAddress);
    check("the error stays", cudaGetLastError() == cudaErrorIllegalAddress && cudaGetLastError() == cudaErrorIllegalAddress);
    CUDA(cudaDeviceReset());
    write_checked<<<1, n>>>(nullptr);
    check("failed assertion", cudaDeviceSynchronize() == cudaErrorAssert);
    CUDA(cudaDeviceReset());
    check("recorded once", cudaGetLastError() == cudaErrorAssert);  // by the synchronising call above
    check("no error after a reset", cudaGetLastError() == cudaSuccess);
    std::vector<int> got(n);
    CUDA(cudaMemset(d, 0, n * sizeof(int)));
    write<<<1, n>>>(d);
    CUDA(cudaMemcpy(got.data(), d, n * sizeof(int), cudaMemcpyDeviceToHost));
    check_equal("works after a reset", got, std::vector<int>(n, 7));
  }
  cudaTextureObject_t t;
  check("textures are refused", cudaCreateTextureObject(&t, nullptr, nullptr, nullptr) == cudaErrorNotSupported);
  check("and recorded", cudaGetLastError() == cudaErrorNotSupported);
  return finish();
}
