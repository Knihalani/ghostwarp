// Small kernels for programs that go through the whole planner. Compiled to vectors.ptx by kernels.sh.
#include "cuda_min.h"

#define X (blockIdx.x * blockDim.x + threadIdx.x)
#define Y (blockIdx.y * blockDim.y + threadIdx.y)

extern "C" __global__ void fill(float* out, float v, int n) {
  int i = X;
  if (i < n) out[i] = v;
}
extern "C" __global__ void axpby(float a, const float* x, float b, const float* y, float* out, int n) {
  int i = X;
  if (i >= n) return;
  out[i] = a * x[i] + b * y[i];
}
extern "C" __global__ void scale(float* x, float s, unsigned long n) {
  unsigned long i = X;
  if (i < n) x[i] *= s;
}
// Writes only where the data say so: the old contents show through.
extern "C" __global__ void keep_above(const float* x, float* out, float limit, int n) {
  int i = X;
  if (i < n && x[i] > limit) out[i] = x[i];
}
// Reads anywhere in x.
extern "C" __global__ void gather(const float* x, const int* index, float* out, int n) {
  int i = X;
  if (i < n) out[i] = x[index[i] & (n - 1)];
}
// Reads the neighbours, three rows of nx cells at a time.
extern "C" __global__ void blur(const float* x, float* out, int nx, int ny) {
  int i = X, j = Y;
  if (i > 0 && j > 0 && i < nx - 1 && j < ny - 1) out[j * nx + i] = 0.5f * x[j * nx + i] + 0.125f * (x[j * nx + i - 1] + x[j * nx + i + 1] + x[(j - 1) * nx + i] + x[(j + 1) * nx + i]);
}
// One value per block.
extern "C" __global__ void first_of_block(const float* x, float* out) {
  if (threadIdx.x == 0) out[blockIdx.x] = x[blockIdx.x * blockDim.x] + x[blockIdx.x * blockDim.x + blockDim.x - 1];
}
