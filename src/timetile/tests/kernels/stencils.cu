// Stencils as people write them. Compiled to stencils_O*.ptx by kernels.sh.
#include "cuda_min.h"

#define X (blockIdx.x * blockDim.x + threadIdx.x)
#define Y (blockIdx.y * blockDim.y + threadIdx.y)

// The textbook Jacobi iteration with a boundary test.
extern "C" __global__ void jacobi(const float* in, float* out, int nx, int ny) {
  int x = X, y = Y;
  if (x > 0 && x < nx - 1 && y > 0 && y < ny - 1) {
    int i = y * nx + x;
    out[i] = 0.25f * (in[i - 1] + in[i + 1] + in[i - nx] + in[i + nx]);
  }
}

// Heat equation: parameters by value, 64-bit indices, early return.
extern "C" __global__ void heat(float* __restrict__ next, const float* __restrict__ u, long nx, long ny, float dt, float dx) {
  long x = X, y = Y;
  if (x == 0 || y == 0 || x >= nx - 1 || y >= ny - 1) return;
  const float* c = u + y * nx + x;
  next[y * nx + x] = *c + dt / (dx * dx) * (c[1] + c[-1] + c[nx] + c[-nx] - 4.0f * *c);
}

// Fourth order: two cells in every direction, a constant pitch.
extern "C" __global__ void wide(const float* in, float* out, int nx, int ny, int pitch) {
  int x = X, y = Y;
  if (x < 2 || y < 2 || x >= nx - 2 || y >= ny - 2) return;
#define U(dx, dy) in[(y + (dy)) * pitch + x + (dx)]
  out[y * pitch + x] = 0.5f * U(0, 0) + 0.15f * (U(-1, 0) + U(1, 0) + U(0, -1) + U(0, 1)) - 0.025f * (U(-2, 0) + U(2, 0) + U(0, -2) + U(0, 2));
}

// Nine cells, a minimum and a division.
extern "C" __global__ void erode(const float* in, float* out, int nx, int ny) {
  int x = X, y = Y;
  if (x > 0 && x < nx - 1 && y > 0 && y < ny - 1) {
    float m = 1e30f;
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) m = fminf(m, in[(y + j) * nx + x + i]);
    out[y * nx + x] = m + (in[y * nx + x] - m) / 3.0f;
  }
}

// Poisson: the right-hand side is a third array.
extern "C" __global__ void poisson(const float* in, float* out, const float* f, int nx, int ny, float h) {
  int x = X, y = Y;
  if (x > 0 && x < nx - 1 && y > 0 && y < ny - 1) {
    int i = y * nx + x;
    out[i] = 0.25f * (in[i - 1] + in[i + 1] + in[i - nx] + in[i + nx] - h * h * f[i]);
  }
}

// The other half of codes that do not swap pointers: every step ends with a copy.
extern "C" __global__ void copy_back(const float* result, float* field, int nx, int ny) {
  int x = X, y = Y;
  if (x > 0 && y > 0 && x < nx - 1 && y < ny - 1) field[y * nx + x] = result[y * nx + x];
}
