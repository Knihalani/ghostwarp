// Stencils and lattice codes: hotspot and srad (Rodinia), a 3-D 7-point stencil (Parboil), game of life, lattice Boltzmann D2Q9, separable convolution,
// wave equation.
#include "program.h"

__global__ void hotspot(const float* power, const float* t, float* out, int rows, int cols, float rx, float ry, float rz, float step) {
  const int c = blockIdx.x * blockDim.x + threadIdx.x, r = blockIdx.y * blockDim.y + threadIdx.y;
  if (c >= cols || r >= rows) return;
  const int n = r == 0 ? r : r - 1, s = r == rows - 1 ? r : r + 1, w = c == 0 ? c : c - 1, e = c == cols - 1 ? c : c + 1;
  const float here = t[r * cols + c];
  out[r * cols + c] = here + step * (power[r * cols + c] + (t[s * cols + c] + t[n * cols + c] - 2.0f * here) * ry +
                                     (t[r * cols + e] + t[r * cols + w] - 2.0f * here) * rx + (80.0f - here) * rz);
}

__global__ void srad_coefficients(const float* j, float* dn, float* ds, float* dw, float* de, float* coef, int rows, int cols, float q0) {
  const int c = blockIdx.x * blockDim.x + threadIdx.x, r = blockIdx.y * blockDim.y + threadIdx.y;
  if (c >= cols || r >= rows) return;
  const int i = r * cols + c;
  const float jc = j[i];
  const float n = j[(r ? r - 1 : 0) * cols + c] - jc, s = j[(r < rows - 1 ? r + 1 : r) * cols + c] - jc;
  const float w = j[r * cols + (c ? c - 1 : 0)] - jc, e = j[r * cols + (c < cols - 1 ? c + 1 : c)] - jc;
  const float g2 = (n * n + s * s + w * w + e * e) / (jc * jc), l = (n + s + w + e) / jc;
  const float num = 0.5f * g2 - (1.0f / 16.0f) * (l * l), den = 1 + .25f * l;
  const float q = num / (den * den);
  float k = 1.0f / (1.0f + (q - q0) / (q0 * (1 + q0)));
  if (k < 0) k = 0;
  else if (k > 1) k = 1;
  dn[i] = n, ds[i] = s, dw[i] = w, de[i] = e, coef[i] = k;
}
__global__ void srad_update(float* j, const float* dn, const float* ds, const float* dw, const float* de, const float* coef, int rows, int cols, float lambda) {
  const int c = blockIdx.x * blockDim.x + threadIdx.x, r = blockIdx.y * blockDim.y + threadIdx.y;
  if (c >= cols || r >= rows) return;
  const int i = r * cols + c;
  const float cn = coef[i], cw = coef[i], cs = coef[(r < rows - 1 ? r + 1 : r) * cols + c], ce = coef[r * cols + (c < cols - 1 ? c + 1 : c)];
  j[i] = j[i] + 0.25f * lambda * (cn * dn[i] + cs * ds[i] + cw * dw[i] + ce * de[i]);
}

__global__ void stencil3d(const float* a, float* b, int nx, int ny, int nz, float c0, float c1) {
  const int i = threadIdx.x + blockIdx.x * blockDim.x + 1, j = threadIdx.y + blockIdx.y * blockDim.y + 1;
  if (i >= nx - 1 || j >= ny - 1) return;
  for (int k = 1; k < nz - 1; k++) {
    const int p = i + nx * (j + ny * k);
    b[p] = c1 * (a[p + 1] + a[p - 1] + a[p + nx] + a[p - nx] + a[p + nx * ny] + a[p - nx * ny]) - c0 * a[p];
  }
}

__global__ void life(const unsigned char* a, unsigned char* b, int w, int h) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= w * h) return;
  const int x = i % w, y = i / w;
  int alive = 0;
  for (int dy = -1; dy <= 1; dy++)
    for (int dx = -1; dx <= 1; dx++)
      if (dx || dy) alive += a[(y + dy + h) % h * w + (x + dx + w) % w];
  b[i] = alive == 3 || (alive == 2 && a[i]);
}

__constant__ int kEx[9] = {0, 1, 0, -1, 0, 1, -1, -1, 1};
__constant__ int kEy[9] = {0, 0, 1, 0, -1, 1, 1, -1, -1};
__constant__ float kW[9] = {4.f / 9, 1.f / 9, 1.f / 9, 1.f / 9, 1.f / 9, 1.f / 36, 1.f / 36, 1.f / 36, 1.f / 36};
__global__ void lattice_boltzmann(const float* f, float* g, int nx, int ny, float omega) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= nx || y >= ny) return;
  float in[9], rho = 0, ux = 0, uy = 0;
  for (int q = 0; q < 9; q++) {
    const int sx = (x - kEx[q] + nx) % nx, sy = (y - kEy[q] + ny) % ny;
    in[q] = f[(q * ny + sy) * nx + sx];
    rho += in[q];
    ux += in[q] * float(kEx[q]);
    uy += in[q] * float(kEy[q]);
  }
  ux /= rho, uy /= rho;
  const float usq = 1.5f * (ux * ux + uy * uy);
  for (int q = 0; q < 9; q++) {
    const float eu = 3.0f * (float(kEx[q]) * ux + float(kEy[q]) * uy);
    const float eq = kW[q] * rho * (1.0f + eu + 0.5f * eu * eu - usq);
    g[(q * ny + y) * nx + x] = in[q] - omega * (in[q] - eq);
  }
}

// Convolution of rows with the block's part of the row, and both margins, in shared memory.
constexpr int kRadius = 4;
__global__ void convolve_rows(const float* in, float* out, const float* kernel, int w, int h) {
  __shared__ float s[64 + 2 * kRadius];
  const int y = blockIdx.y, x0 = blockIdx.x * 64, t = threadIdx.x;
  auto load = [&](int x) { return x < 0 || x >= w ? 0.0f : in[y * w + x]; };
  s[t + kRadius] = load(x0 + t);
  if (t < kRadius) {
    s[t] = load(x0 - kRadius + t);
    s[t + 64 + kRadius] = load(x0 + 64 + t);
  }
  __syncthreads();
  float sum = 0;
  for (int k = -kRadius; k <= kRadius; k++) sum += s[t + kRadius + k] * kernel[k + kRadius];
  if (x0 + t < w) out[y * w + x0 + t] = sum;
}

__global__ void wave(const double* now, double* old, int n, double c) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i == 0 || i >= n - 1) return;
  old[i] = 2.0 * now[i] - old[i] + c * (now[i + 1] - 2.0 * now[i] + now[i - 1]);
}

int main() {
  const int shapes[][2] = {{1, 1}, {1, 9}, {3, 2}, {16, 16}, {65, 33}, {128, 130}, {257, 200}};
  for (auto [rows, cols] : shapes) {
    const int n = rows * cols;
    Random r(n);
    for (int steps : {1, 2, 7, 60}) {
      Buffer<float> power(make<float>(n, [&](size_t) { return r.uniform(); })), t0(make<float>(n, [&](size_t) { return 60 + 40 * r.uniform(); })), t1(n);
      float *from = t0, *to = t1;
      for (int s = 0; s < steps; s++) {
        LAUNCH(hotspot, dim3(blocks_for(cols, 16), blocks_for(rows, 16)), dim3(16, 16), power, from, to, rows, cols, 0.1f, 0.12f, 0.03f, 0.5f);
        std::swap(from, to);
      }
      save(at("hotspot_a", rows, cols, steps), t0.get(), 1e-5);
      save(at("hotspot_b", rows, cols, steps), steps ? t1.get() : t0.get(), 1e-5);
    }
    Buffer<float> j(make<float>(n, [&](size_t) { return 1 + r.uniform(); })), dn(n), ds(n), dw(n), de(n), coef(n);
    const dim3 grid(blocks_for(cols, 16), blocks_for(rows, 8)), block(16, 8);
    for (int i = 0; i < 12; i++) {
      LAUNCH(srad_coefficients, grid, block, j, dn, ds, dw, de, coef, rows, cols, 0.05f + 0.01f * i);
      LAUNCH(srad_update, grid, block, j, dn, ds, dw, de, coef, rows, cols, 0.5f);
    }
    save(at("srad", rows, cols), j.get(), 1e-4);
    if (rows > 2 && cols > 2) {
      Buffer<unsigned char> a(make<unsigned char>(n, [&](size_t) { return r.below(3) == 0; })), b(n);
      for (int i = 0; i < 20; i++) {
        LAUNCH(life, blocks_for(n, 100), 100, a, b, cols, rows);
        LAUNCH(life, blocks_for(n, 100), 100, b, a, cols, rows);
      }
      save(at("life", rows, cols), a.get());
    }
    Buffer<float> f(make<float>(9 * n, [&](size_t i) { return (i < size_t(n) ? 4.f / 9 : 1.f / 12) * (1 + 0.1f * r.uniform()); })), g(9 * n);
    for (int i = 0; i < 10; i++) {
      LAUNCH(lattice_boltzmann, dim3(blocks_for(cols, 32), blocks_for(rows, 4)), dim3(32, 4), f, g, cols, rows, 1.2f);
      LAUNCH(lattice_boltzmann, dim3(blocks_for(cols, 32), blocks_for(rows, 4)), dim3(32, 4), g, f, cols, rows, 1.2f);
    }
    save(at("lattice_boltzmann", rows, cols), f.get(), 1e-5);
    Buffer<float> image(make<float>(n, [&](size_t) { return r.uniform(); })), smooth(n), weights(make<float>(9, [](size_t i) { return 1.0f / float(3 + i); }));
    for (int i = 0; i < 3; i++) LAUNCH(convolve_rows, dim3(blocks_for(cols, 64), rows), 64, image, smooth, weights, cols, rows);
    save(at("convolve_rows", rows, cols), smooth.get(), 1e-6);
    Buffer<double> now(make<double>(n, [&](size_t i) { return double(i % 17) / 17; })), old(make<double>(n, [&](size_t i) { return double(i % 17) / 17; }));
    for (int i = 0; i < 50; i++) {
      LAUNCH(wave, blocks_for(n, 128), 128, now, old, n, 0.25);
      LAUNCH(wave, blocks_for(n, 128), 128, old, now, n, 0.25);
    }
    save(at("wave", n), now.get(), 1e-12);
  }
  const int boxes[][3] = {{3, 3, 3}, {5, 4, 9}, {34, 18, 10}, {64, 64, 32}, {67, 35, 20}};
  for (auto [x, y, z] : boxes) {
    for (int steps : {1, 2, 11}) {
      const int n = x * y * z;
      Random r(n);
      const std::vector<float> start = make<float>(n, [&](size_t) { return r.uniform(); });
      Buffer<float> a(start), b(start);
      float *from = a, *to = b;
      for (int s = 0; s < steps; s++) {
        LAUNCH(stencil3d, dim3(blocks_for(x - 2, 32), blocks_for(y - 2, 4)), dim3(32, 4), from, to, x, y, z, 1.0f / 6, 1.0f / 36);
        std::swap(from, to);
      }
      save(at("stencil3d_a", x, y, z) + "/" + std::to_string(steps), a.get(), 1e-6);
      save(at("stencil3d_b", x, y, z) + "/" + std::to_string(steps), b.get(), 1e-6);
    }
  }
  return finish();
}
