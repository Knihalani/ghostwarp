// Heat flow on a plate: a time loop that launches one stencil kernel after the other and swaps two buffers.
#include <cuda_runtime.h>

#include <utility>
#include <vector>

#include "check.h"

__global__ void jacobi_step(const float* in, float* out, int nx, int ny) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= nx || y >= ny) return;
  const int i = y * nx + x;
  if (x == 0 || y == 0 || x == nx - 1 || y == ny - 1) {
    out[i] = in[i];
    return;
  }
  out[i] = 0.25f * (in[i - 1] + in[i + 1] + in[i - nx] + in[i + nx]);
}

int main() {
  const int nx = 256, ny = 192, steps = 100;
  const size_t bytes = nx * ny * sizeof(float);
  std::vector<float> plate(nx * ny, 0.0f);
  for (int x = 0; x < nx; x++) plate[x] = 100.0f;  // the hot edge
  for (int y = 0; y < ny; y++) plate[y * nx] = float(y);

  float *a, *b;
  CUDA(cudaMalloc(&a, bytes));
  CUDA(cudaMalloc(&b, bytes));
  CUDA(cudaMemcpy(a, plate.data(), bytes, cudaMemcpyHostToDevice));
  const dim3 block(32, 16), grid(nx / 32, ny / 16);
  for (int s = 0; s < steps; s++) {
    jacobi_step<<<grid, block>>>(a, b, nx, ny);
    std::swap(a, b);
  }
  std::vector<float> got(nx * ny);
  CUDA(cudaMemcpy(got.data(), a, bytes, cudaMemcpyDeviceToHost));

  std::vector<float> next = plate;
  for (int s = 0; s < steps; s++) {
    for (int y = 1; y < ny - 1; y++) {
      for (int x = 1; x < nx - 1; x++) {
        const int i = y * nx + x;
        next[i] = 0.25f * (plate[i - 1] + plate[i + 1] + plate[i - nx] + plate[i + nx]);
      }
    }
    std::swap(plate, next);
  }
  check_equal("temperatures", got, plate);  // additions and one scaling, in the same order: bit for bit
  CUDA(cudaFree(a));
  CUDA(cudaFree(b));
  return finish();
}
