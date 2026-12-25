// Batches of tiny launches with one synchronisation each. The engine runs a batch as one loop, but the variants of its kernel must still be compared:
// a kernel that is only ever launched in batches used to stay in the interpreter.
#include <cuda_runtime.h>
#include <ghostwarp/ghostwarp.h>

#include <cstdio>
#include <cstring>

__global__ void halve(float* y) { y[threadIdx.x] = y[threadIdx.x] * 0.5f + 1.0f; }

int main() {
  float* y;
  cudaMalloc(&y, 256 * sizeof(float));
  cudaMemset(y, 0, 256 * sizeof(float));
  for (int batch = 0; batch < 20; batch++) {
    for (int i = 0; i < 1000; i++) halve<<<1, 256>>>(y);
    cudaDeviceSynchronize();
    if (batch == 0) gwQuiesce();   // until vector code has been compiled
  }
  float got[256];
  cudaMemcpy(got, y, sizeof got, cudaMemcpyDeviceToHost);
  for (float v : got)
    if (v != 2.0f) return std::printf("wrong result: %g\n", v), 1;

  gwEnableReports(1);
  halve<<<1, 256>>>(y);
  cudaDeviceSynchronize();
  gwLaunchReport r{};
  r.struct_size = sizeof r;
  if (gwGetLaunchReport(nullptr, &r) != GW_OK) return std::printf("no report\n"), 1;
  std::printf("%s\n", r.backend);
  return std::strncmp(r.backend, "interp", sizeof r.backend) == 0 || cudaGetLastError() != cudaSuccess;
}
