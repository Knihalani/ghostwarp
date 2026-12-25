// The Mandelbrot set: neighbouring threads leave the loop after very different numbers of iterations.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

__host__ __device__ inline int iterations(int px, int py, int width, int height, int limit) {
  const double cx = -2.2 + 3.2 * px / width, cy = -1.2 + 2.4 * py / height;
  double x = 0, y = 0;
  int n = 0;
  while (n < limit && x * x + y * y <= 4.0) {
    const double t = x * x - y * y + cx;
    y = 2 * x * y + cy;
    x = t;
    n++;
  }
  return n;
}

__global__ void mandelbrot(int* image, int width, int height, int limit) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x < width && y < height) image[y * width + x] = iterations(x, y, width, height, limit);
}

int main() {
  const int width = 320, height = 200, limit = 200;
  std::vector<int> image(width * height), expected(width * height);
  int* d;
  CUDA(cudaMalloc(&d, image.size() * sizeof(int)));
  mandelbrot<<<dim3((width + 15) / 16, (height + 15) / 16), dim3(16, 16)>>>(d, width, height, limit);
  CUDA(cudaMemcpy(image.data(), d, image.size() * sizeof(int), cudaMemcpyDeviceToHost));
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) expected[y * width + x] = iterations(x, y, width, height, limit);
  }
  // Fused multiply-add moves the orbits a little, which matters only right on the edge of the set.
  int different = 0;
  for (size_t i = 0; i < image.size(); i++) different += image[i] != expected[i];
  check("escape times", different <= int(image.size()) / 200);
  std::printf("  %d of %zu pixels differ from the host's\n", different, image.size());
  for (int y = 0; y < height; y += 12) {
    for (int x = 0; x < width; x += 5) std::putchar(" .:-=+*#%@"[image[y * width + x] * 9 / limit]);
    std::putchar('\n');
  }
  CUDA(cudaFree(d));
  return finish();
}
