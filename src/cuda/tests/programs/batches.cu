// Ways to launch a kernel that once left it in the interpreter for the whole process, 30 to 300 times slower than its vector code:
// - only in batches of tiny launches with one synchronisation each, which the engine runs as one loop,
// - with a grid that grows from launch to launch, so that every new size starts from what the last one had,
// - in launches so short that only the chunks of the interpreter took long enough to be timed.
#include <cuda_runtime.h>
#include <ghostwarp/ghostwarp.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

__global__ void halve(float* y) { y[threadIdx.x] = y[threadIdx.x] * 0.5f + 1.0f; }
__global__ void saxpy(float a, const float* x, float* y, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = a * x[i] + y[i];
}
__global__ void prefix_step(const int* a, int* b, int d, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) b[i] = i >= d ? a[i] + a[i - d] : a[i];
}

// Launches once more with reports, and tells which back end ran.
template <class Launch> bool compiled(const char* what, Launch launch) {
  gwEnableReports(1);
  launch();
  cudaDeviceSynchronize();
  gwLaunchReport r{};
  r.struct_size = sizeof r;
  const bool known = gwGetLaunchReport(nullptr, &r) == GW_OK;
  gwEnableReports(0);
  std::printf("%s: %s\n", what, known ? r.backend : "no report");
  return known && std::strncmp(r.backend, "interp", sizeof r.backend) != 0;
}

bool batches() {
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
    if (v != 2.0f) return std::printf("wrong result: %g\n", v), false;
  return compiled("batches", [&] { halve<<<1, 256>>>(y); });
}

bool growing_grids() {
  const int most = 1 << 20;
  float *x, *y;
  cudaMalloc(&x, most * sizeof(float));
  cudaMalloc(&y, most * sizeof(float));
  cudaMemset(x, 0, most * sizeof(float));
  cudaMemset(y, 0, most * sizeof(float));
  const auto launch = [&](int n) { saxpy<<<(n + 255) / 256, 256>>>(2.0f, x, y, n); };
  for (int n = 1024; n <= most; n *= 2)
    for (int i = 0; i < 20; i++) launch(n), cudaDeviceSynchronize();
  gwQuiesce();
  bool good = true;
  for (int n = 1024; n <= most; n *= 2) {
    for (int i = 0; i < 300 && n <= 1 << 16; i++) launch(n), cudaDeviceSynchronize();  // time for a race
    good &= compiled(("saxpy of " + std::to_string(n)).c_str(), [&] { launch(n); });
  }
  return good;
}

bool short_launches() {
  bool good = true;
  for (const int n : {1000, 2000, 3000}) {
    std::vector<int> ones(n, 1), got(n);
    int *a, *b;
    cudaMalloc(&a, n * sizeof(int));
    cudaMalloc(&b, n * sizeof(int));
    for (int repeat = 0; repeat < 100; repeat++) {
      cudaMemcpy(a, ones.data(), n * sizeof(int), cudaMemcpyHostToDevice);
      for (int d = 1; d < n; d *= 2) {
        prefix_step<<<(n + 127) / 128, 128>>>(a, b, d, n);
        cudaDeviceSynchronize();
        std::swap(a, b);
      }
      if (repeat < 2) gwQuiesce();
    }
    cudaMemcpy(got.data(), a, n * sizeof(int), cudaMemcpyDeviceToHost);
    for (int i = 0; i < n; i++)
      if (got[i] != i + 1) return std::printf("wrong sum: %d at %d\n", got[i], i), false;
    good &= compiled(("prefix sum of " + std::to_string(n)).c_str(), [&] { prefix_step<<<(n + 127) / 128, 128>>>(a, b, 1, n); });
  }
  return good;
}

int main() {
  const bool good = batches() & growing_grids() & short_launches();
  return !good || cudaGetLastError() != cudaSuccess;
}
