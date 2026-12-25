// Many launches that depend on each other, which the engine may fuse, tile in time or replace by library calls: PolyBench kernels (2mm, atax, bicg, mvt,
// gesummv, syrk, syr2k, correlation, Gram-Schmidt, fdtd-2d, 2-D and 3-D convolution, jacobi-1d), conjugate gradients, Gray-Scott, heat flow with a
// residual, chains of maps, PageRank.
#include "program.h"
#ifdef DOUBLE
using real = double;
constexpr double kEps = 1e-12;
#else
using real = float;
constexpr double kEps = 1e-5;
#endif

#define INDEX2                                               \
  const int j = blockIdx.x * blockDim.x + threadIdx.x;       \
  const int i = blockIdx.y * blockDim.y + threadIdx.y
#define INDEX1 const int i = blockIdx.x * blockDim.x + threadIdx.x

__global__ void mm(const real* a, const real* b, real* c, int ni, int nk, int nj) {  // sums in memory, as PolyBench writes it
  INDEX2;
  if (i >= ni || j >= nj) return;
  c[i * nj + j] = 0;
  for (int k = 0; k < nk; k++) c[i * nj + j] += a[i * nk + k] * b[k * nj + j];
}
__global__ void gemm_scaled(const real* a, const real* b, real* c, int ni, int nk, int nj, real alpha, real beta) {
  INDEX2;
  if (i >= ni || j >= nj) return;
  c[i * nj + j] *= beta;
  for (int k = 0; k < nk; k++) c[i * nj + j] += alpha * a[i * nk + k] * b[k * nj + j];
}
__global__ void atax_1(const real* a, const real* x, real* tmp, int nx, int ny) {
  INDEX1;
  if (i >= nx) return;
  tmp[i] = 0;
  for (int j = 0; j < ny; j++) tmp[i] += a[i * ny + j] * x[j];
}
__global__ void atax_2(const real* a, real* y, const real* tmp, int nx, int ny) {
  INDEX1;
  if (i >= ny) return;
  y[i] = 0;
  for (int k = 0; k < nx; k++) y[i] += a[k * ny + i] * tmp[k];
}
__global__ void gesummv(const real* a, const real* b, const real* x, real* y, real* tmp, int n) {
  INDEX1;
  if (i >= n) return;
  tmp[i] = 0, y[i] = 0;
  for (int j = 0; j < n; j++) {
    tmp[i] += a[i * n + j] * x[j];
    y[i] += b[i * n + j] * x[j];
  }
  y[i] = real(1.5) * tmp[i] + real(0.5) * y[i];
}
__global__ void syrk(const real* a, real* c, int n, int m, real alpha, real beta) {
  INDEX2;
  if (i >= n || j >= n) return;
  c[i * n + j] *= beta;
  for (int k = 0; k < m; k++) c[i * n + j] += alpha * a[i * m + k] * a[j * m + k];
}
__global__ void syr2k(const real* a, const real* b, real* c, int n, int m, real alpha, real beta) {
  INDEX2;
  if (i >= n || j >= n) return;
  c[i * n + j] *= beta;
  for (int k = 0; k < m; k++) c[i * n + j] += alpha * a[i * m + k] * b[j * m + k] + alpha * b[i * m + k] * a[j * m + k];
}
__global__ void mean_of_columns(real* mean, const real* data, int m, int n) {
  INDEX1;
  if (i >= m) return;
  mean[i] = 0;
  for (int k = 0; k < n; k++) mean[i] += data[k * m + i];
  mean[i] /= real(n);
}
__global__ void centre(const real* mean, real* data, int m, int n) {
  INDEX2;
  if (i < n && j < m) data[i * m + j] -= mean[j];
}
__global__ void covariance(real* c, const real* data, int m, int n) {  // a triangle, mirrored
  INDEX1;
  if (i >= m) return;
  for (int k = i; k < m; k++) {
    c[i * m + k] = 0;
    for (int r = 0; r < n; r++) c[i * m + k] += data[r * m + i] * data[r * m + k];
    c[k * m + i] = c[i * m + k];
  }
}
__global__ void gramschmidt_1(const real* a, real* r, int ni, int nj, int k) {
  if (threadIdx.x) return;
  real s = 0;
  for (int i = 0; i < ni; i++) s += a[i * nj + k] * a[i * nj + k];
  r[k * nj + k] = sqrt(s);
}
__global__ void gramschmidt_2(const real* a, const real* r, real* q, int ni, int nj, int k) {
  INDEX1;
  if (i < ni) q[i * nj + k] = a[i * nj + k] / r[k * nj + k];
}
__global__ void gramschmidt_3(real* a, real* r, const real* q, int ni, int nj, int k) {
  const int j = blockIdx.x * blockDim.x + threadIdx.x;
  if (j <= k || j >= nj) return;
  r[k * nj + j] = 0;
  for (int i = 0; i < ni; i++) r[k * nj + j] += q[i * nj + k] * a[i * nj + j];
  for (int i = 0; i < ni; i++) a[i * nj + j] -= q[i * nj + k] * r[k * nj + j];
}
__global__ void fdtd_1(const real* source, real* ex, real* ey, const real* hz, int nx, int ny, int t) {
  INDEX2;
  if (i >= nx || j >= ny) return;
  if (i == 0) ey[i * ny + j] = source[t];
  else ey[i * ny + j] = ey[i * ny + j] - real(0.5) * (hz[i * ny + j] - hz[(i - 1) * ny + j]);
}
__global__ void fdtd_2(real* ex, const real* ey, const real* hz, int nx, int ny) {
  INDEX2;
  if (i < nx && j < ny && j > 0) ex[i * (ny + 1) + j] = ex[i * (ny + 1) + j] - real(0.5) * (hz[i * ny + j] - hz[i * ny + j - 1]);
}
__global__ void fdtd_3(const real* ex, const real* ey, real* hz, int nx, int ny) {
  INDEX2;
  if (i < nx && j < ny) hz[i * ny + j] = hz[i * ny + j] - real(0.7) * (ex[i * (ny + 1) + j + 1] - ex[i * (ny + 1) + j] + ey[(i + 1) * ny + j] - ey[i * ny + j]);
}
__global__ void convolution_2d(const real* a, real* b, int ni, int nj) {
  INDEX2;
  if (i < 1 || j < 1 || i >= ni - 1 || j >= nj - 1) return;
  const real c11 = 0.2, c21 = 0.5, c31 = -0.8, c12 = -0.3, c22 = 0.6, c32 = -0.9, c13 = 0.4, c23 = 0.7, c33 = 0.1;
  b[i * nj + j] = c11 * a[(i - 1) * nj + j - 1] + c21 * a[(i - 1) * nj + j] + c31 * a[(i - 1) * nj + j + 1] + c12 * a[i * nj + j - 1] + c22 * a[i * nj + j] +
                  c32 * a[i * nj + j + 1] + c13 * a[(i + 1) * nj + j - 1] + c23 * a[(i + 1) * nj + j] + c33 * a[(i + 1) * nj + j + 1];
}
__global__ void jacobi_1d(const real* a, real* b, int n) {
  INDEX1;
  if (i > 0 && i < n - 1) b[i] = real(0.33333) * (a[i - 1] + a[i] + a[i + 1]);
}
__global__ void copy_1d(const real* b, real* a, int n) {
  INDEX1;
  if (i > 0 && i < n - 1) a[i] = b[i];
}

__global__ void laplace_apply(const real* p, real* q, int n) {  // of an n x n grid with zero borders
  const int k = blockIdx.x * blockDim.x + threadIdx.x;
  if (k >= n * n) return;
  const int x = k % n, y = k / n;
  real s = 4 * p[k];
  if (x > 0) s -= p[k - 1];
  if (x < n - 1) s -= p[k + 1];
  if (y > 0) s -= p[k - n];
  if (y < n - 1) s -= p[k + n];
  q[k] = s;
}
__global__ void dot_blocks(const real* a, const real* b, real* out, int n) {
  __shared__ real s[128];
  const int t = threadIdx.x;
  real sum = 0;
  for (int i = blockIdx.x * 128 + t; i < n; i += gridDim.x * 128) sum += a[i] * b[i];
  s[t] = sum;
  __syncthreads();
  for (int half = 64; half; half /= 2) {
    if (t < half) s[t] += s[t + half];
    __syncthreads();
  }
  if (!t) out[blockIdx.x] = s[0];
}
__global__ void axpy(real a, const real* x, real* y, int n) {
  INDEX1;
  if (i < n) y[i] += a * x[i];
}
__global__ void xpay(const real* x, real a, real* y, int n) {
  INDEX1;
  if (i < n) y[i] = x[i] + a * y[i];
}

__global__ void gray_scott(const real* u, const real* v, real* u2, real* v2, int w, int h, real feed, real kill) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= w || y >= h) return;
  const int k = y * w + x, l = y * w + (x + w - 1) % w, r = y * w + (x + 1) % w, a = (y + h - 1) % h * w + x, b = (y + 1) % h * w + x;
  const real uvv = u[k] * v[k] * v[k];
  u2[k] = u[k] + real(0.16) * (u[l] + u[r] + u[a] + u[b] - 4 * u[k]) - uvv + feed * (1 - u[k]);
  v2[k] = v[k] + real(0.08) * (v[l] + v[r] + v[a] + v[b] - 4 * v[k]) + uvv - (feed + kill) * v[k];
}
__global__ void heat_step(const real* a, real* b, real* residual, int w, int h) {
  __shared__ real worst[64];
  const int t = threadIdx.y * 8 + threadIdx.x, x = blockIdx.x * 8 + threadIdx.x, y = blockIdx.y * 8 + threadIdx.y;
  worst[t] = 0;
  if (x > 0 && y > 0 && x < w - 1 && y < h - 1) {
    const int k = y * w + x;
    b[k] = real(0.25) * (a[k - 1] + a[k + 1] + a[k - w] + a[k + w]);
    worst[t] = fabs(b[k] - a[k]);
  }
  __syncthreads();
  for (int half = 32; half; half /= 2) {
    if (t < half) worst[t] = fmax(worst[t], worst[t + half]);
    __syncthreads();
  }
  if (!t) residual[blockIdx.y * gridDim.x + blockIdx.x] = worst[0];
}
__global__ void map_scale(const real* a, real* b, int n, real f) {
  INDEX1;
  if (i < n) b[i] = a[i] * f;
}
__global__ void map_square(const real* a, real* b, int n) {
  INDEX1;
  if (i < n) b[i] = a[i] * a[i] - b[i];
}
__global__ void map_shift(const real* a, real* b, int n, int by) {  // reads other elements than its own
  INDEX1;
  if (i < n) b[i] = a[(i + by) % n];
}
__global__ void rank_push(const int* start, const int* to, const real* rank, real* next, int n, int width) {
  INDEX1;
  if (i >= n) return;
  real s = 0;
  for (int e = 0; e < width; e++) {
    const int from = to[i * width + e];
    s += rank[from] / real(start[from] + 1);
  }
  next[i] = real(0.15) / real(n) + real(0.85) * s;
}

static real total(const Buffer<real>& parts) {
  real s = 0;
  for (real x : parts.get()) s += x;
  return s;
}

int main() {
  const dim3 b2(32, 8);
  auto g2 = [&](int rows, int cols) { return dim3(blocks_for(cols, 32), blocks_for(rows, 8)); };
  const int shapes[][3] = {{1, 1, 1}, {2, 3, 5}, {17, 33, 9}, {64, 64, 64}, {100, 70, 130}};
  for (auto [ni, nk, nj] : shapes) {
    Random r(ni * nk + nj);
    auto random = [&](int n) { return make<real>(n, [&](size_t) { return r.uniform() - 0.3f; }); };
    Buffer<real> a(random(ni * nk)), b(random(nk * nj)), c(ni * nj), d(random(nj * nj)), e(random(ni * nj)), s(random(ni * ni)), a2(random(ni * nk));
    for (int t = 0; t < 3; t++) {  // 2mm: d and c are intermediate or updated in place
      LAUNCH(mm, g2(ni, nj), b2, a, b, c, ni, nk, nj);
      LAUNCH(mm, g2(ni, nj), b2, c, d, e, ni, nj, nj);
      LAUNCH(gemm_scaled, g2(ni, nj), b2, a, b, e, ni, nk, nj, real(0.5), real(0.25));
      LAUNCH(syrk, g2(ni, ni), b2, a, s, ni, nk, real(0.3), real(0.7));
      LAUNCH(syr2k, g2(ni, ni), b2, a, a2, s, ni, nk, real(0.2), real(0.9));
    }
    save(at("mm", ni, nk, nj), c.get(), kEps);
    save(at("2mm", ni, nk, nj), e.get(), kEps);
    save(at("syrk", ni, nk), s.get(), kEps);
    Buffer<real> x(random(nk)), tmp(ni), y(nk), p(random(ni)), q(nk), sq(random(ni * ni)), sq2(random(ni * ni)), z(ni), z2(ni);
    for (int t = 0; t < 3; t++) {
      LAUNCH(atax_1, blocks_for(ni, 64), 64, a, x, tmp, ni, nk);
      LAUNCH(atax_2, blocks_for(nk, 64), 64, a, y, tmp, ni, nk);
      LAUNCH(atax_2, blocks_for(nk, 64), 64, a, q, p, ni, nk);
      LAUNCH(gesummv, blocks_for(ni, 64), 64, sq, sq2, p, z, z2, ni);
    }
    save(at("atax", ni, nk), y.get(), kEps * 10);
    save(at("bicg", ni, nk), q.get(), kEps * 10);
    save(at("gesummv", ni), z.get(), kEps * 10);
    Buffer<real> mean(nk), cov(nk * nk), qq(ni * nk), rr(nk * nk);
    LAUNCH(mean_of_columns, blocks_for(nk, 32), 32, mean, a, nk, ni);
    LAUNCH(centre, g2(ni, nk), b2, mean, a, nk, ni);
    LAUNCH(covariance, blocks_for(nk, 32), 32, cov, a, nk, ni);
    save(at("covariance", ni, nk), cov.get(), kEps * 10);
    if (ni >= nk) {
      rr.zero(), qq.zero();
      for (int k = 0; k < nk; k++) {
        LAUNCH(gramschmidt_1, 1, 32, a2, rr, ni, nk, k);
        LAUNCH(gramschmidt_2, blocks_for(ni, 32), 32, a2, rr, qq, ni, nk, k);
        LAUNCH(gramschmidt_3, blocks_for(nk, 32), 32, a2, rr, qq, ni, nk, k);
      }
      save(at("gramschmidt_r", ni, nk), rr.get(), kEps * 1000);
    }
  }
  const int fields[][3] = {{1, 1, 3}, {2, 2, 5}, {9, 40, 1}, {33, 31, 20}, {128, 100, 50}, {300, 257, 15}};
  for (auto [nx, ny, steps] : fields) {
    Random r(nx * ny);
    auto random = [&](int n) { return make<real>(n, [&](size_t) { return r.uniform(); }); };
    Buffer<real> source(make<real>(steps, [](size_t i) { return real(i); })), ex(random(nx * (ny + 1))), ey(random((nx + 1) * ny)), hz(random(nx * ny));
    for (int t = 0; t < steps; t++) {
      LAUNCH(fdtd_1, g2(nx, ny), b2, source, ex, ey, hz, nx, ny, t);
      LAUNCH(fdtd_2, g2(nx, ny), b2, ex, ey, hz, nx, ny);
      LAUNCH(fdtd_3, g2(nx, ny), b2, ex, ey, hz, nx, ny);
    }
    save(at("fdtd_hz", nx, ny, steps), hz.get(), kEps * 10);
    save(at("fdtd_ex", nx, ny, steps), ex.get(), kEps * 10);
    save(at("fdtd_ey", nx, ny, steps), ey.get(), kEps * 10);
    Buffer<real> a(random(nx * ny)), b(random(nx * ny));
    LAUNCH(convolution_2d, g2(nx, ny), b2, a, b, nx, ny);
    save(at("convolution_2d", nx, ny), b.get(), kEps);
    const int n = nx * ny;
    for (int t = 0; t < 2 * steps; t++) {
      LAUNCH(jacobi_1d, blocks_for(n, 256), 256, a, b, n);
      LAUNCH(copy_1d, blocks_for(n, 256), 256, b, a, n);
    }
    save(at("jacobi_1d", n, steps), a.get(), kEps);
    // u and v swap after every step; the residual of the heat flow is only looked at now and then.
    std::vector<real> v0(n);
    for (int y = nx / 3; y < nx / 2 + 1 && y < nx; y++)
      for (int x = ny / 3; x < ny / 2 + 1; x++) v0[std::min(y * ny + x, n - 1)] = real(0.5);
    Buffer<real> u(make<real>(n, [](size_t) { return 1; })), u2(n), v(v0), v2(n);
    real *pu = u, *pu2 = u2, *pv = v, *pv2 = v2;
    for (int t = 0; t < 2 * steps; t++) {
      LAUNCH(gray_scott, g2(nx, ny), b2, pu, pv, pu2, pv2, ny, nx, real(0.035), real(0.065));
      std::swap(pu, pu2), std::swap(pv, pv2);
    }
    save(at("gray_scott_u", nx, ny, steps), u.get(), kEps);
    save(at("gray_scott_v", nx, ny, steps), v.get(), kEps);
    const std::vector<real> plate = make<real>(n, [&](size_t i) { return i < size_t(ny) ? 100 : 0; });
    Buffer<real> h1(plate), h2(plate), residual(blocks_for(ny, 8) * blocks_for(nx, 8));
    std::vector<real> history;
    real *from = h1, *to = h2;
    for (int t = 0; t < 3 * steps; t++) {
      LAUNCH(heat_step, dim3(blocks_for(ny, 8), blocks_for(nx, 8)), dim3(8, 8), from, to, residual, ny, nx);
      std::swap(from, to);
      if (t % 7 == 6) {
        real worst = 0;
        for (real x : residual.get()) worst = std::max(worst, x);
        history.push_back(worst);
      }
    }
    save(at("heat_residuals", nx, ny, steps), history, kEps * 10);
    save(at("heat", nx, ny, steps), h1.get(), kEps * 10);
  }
  for (int n : {1, 2, 9, 40, 100}) {
    const int size = n * n;
    Random r(n);
    Buffer<real> x(size), res(make<real>(size, [&](size_t) { return r.uniform(); })), p(res.get()), q(size), parts(5);
    x.zero();
    auto dot = [&](const real* a, const real* b) {
      LAUNCH(dot_blocks, 5, 128, a, b, parts, size);
      return total(parts);
    };
    real rr = dot(res, res);
    std::vector<real> history{rr};
    for (int k = 0; k < 12 && rr > real(1e-8); k++) {
      LAUNCH(laplace_apply, blocks_for(size, 128), 128, p, q, n);
      const real alpha = rr / dot(p, q);
      LAUNCH(axpy, blocks_for(size, 128), 128, alpha, p, x, size);
      LAUNCH(axpy, blocks_for(size, 128), 128, -alpha, q, res, size);
      const real next = dot(res, res);
      LAUNCH(xpay, blocks_for(size, 128), 128, res, next / rr, p, size);
      rr = next;
      history.push_back(rr);
    }
    if (n > 2) save(at("cg_history", n), history, kEps * 1000);
    if (n > 2) save(at("cg_x", n), x.get(), kEps * 1000);
    Buffer<real> a(make<real>(size, [&](size_t) { return r.uniform(); })), b(size), c(make<real>(size, [&](size_t) { return r.uniform(); })), d(size);
    for (int t = 0; t < 25; t++) {
      const int blocks = blocks_for(size, 128);
      LAUNCH(map_scale, blocks, 128, a, b, size, real(0.9) - t % 2);
      LAUNCH(map_square, blocks, 128, b, c, size);
      LAUNCH(map_shift, blocks, 128, c, d, size, 1 + t);
      LAUNCH(map_scale, blocks, 128, d, a, t == 7 ? size / 2 : size, real(0.5));
    }
    save(at("maps_a", n), a.get(), kEps * 10);
    save(at("maps_c", n), c.get(), kEps * 10);
    Buffer<int> to(make<int>(size * 6, [&](size_t) { return r.below(size); })), degree(make<int>(size, [&](size_t) { return 5 + r.below(3); }));
    Buffer<real> rank(make<real>(size, [&](size_t) { return real(1) / real(size); })), next(size);
    real *from = rank, *into = next;
    for (int t = 0; t < 21; t++) {
      LAUNCH(rank_push, blocks_for(size, 100), 100, degree, to, from, into, size, 6);
      std::swap(from, into);
    }
    save(at("page_rank", n), next.get(), kEps);
  }
  return finish();
}
