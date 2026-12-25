// Floating-point programs: Black-Scholes, Monte Carlo, DCT 8x8, FFT, matrix products of many shapes, n-body in double, Haar wavelets, a tridiagonal
// solver, a small neural network, numerical integration, math functions.
#include "program.h"

__device__ __host__ float normal_cdf(float d) {
  const float k = 1.0f / (1.0f + 0.2316419f * fabsf(d));
  const float c = 0.39894228040143267793994605993438f * expf(-0.5f * d * d) *
                  (k * (0.31938153f + k * (-0.356563782f + k * (1.781477937f + k * (-1.821255978f + k * 1.330274429f)))));
  return d > 0 ? 1.0f - c : c;
}
__global__ void black_scholes(float* call, float* put, const float* price, const float* strike, const float* years, float rate, float volatility, int n) {
  for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += blockDim.x * gridDim.x) {
    const float root = sqrtf(years[i]);
    const float d1 = (logf(price[i] / strike[i]) + (rate + 0.5f * volatility * volatility) * years[i]) / (volatility * root), d2 = d1 - volatility * root;
    const float c1 = normal_cdf(d1), c2 = normal_cdf(d2), discount = expf(-rate * years[i]);
    call[i] = price[i] * c1 - strike[i] * discount * c2;
    put[i] = strike[i] * discount * (1.0f - c2) - price[i] * (1.0f - c1);
  }
}

// Each thread has its own xorwow generator and counts the points inside the circle.
__global__ void monte_carlo_pi(unsigned* inside, int samples) {
  const int id = blockIdx.x * blockDim.x + threadIdx.x;
  unsigned s[5] = {123456789u ^ (unsigned)id * 1099087573u, 362436069u, 521288629u, 88675123u, 5783321u + id}, d = 6615241;
  unsigned hits = 0;
  auto next = [&] {
    const unsigned t = s[0] ^ (s[0] >> 2);
    s[0] = s[1], s[1] = s[2], s[2] = s[3], s[3] = s[4];
    s[4] = (s[4] ^ (s[4] << 4)) ^ (t ^ (t << 1));
    d += 362437;
    return (s[4] + d) * 2.3283064365386963e-10f;
  };
  for (int i = 0; i < samples; i++) {
    const float x = next(), y = next();
    if (x * x + y * y <= 1.0f) hits++;
  }
  inside[id] = hits;
}

__constant__ float kCos[8][8] = {
    {0.35355339f, 0.35355339f, 0.35355339f, 0.35355339f, 0.35355339f, 0.35355339f, 0.35355339f, 0.35355339f},
    {0.49039264f, 0.41573481f, 0.27778512f, 0.09754516f, -0.09754516f, -0.27778512f, -0.41573481f, -0.49039264f},
    {0.46193977f, 0.19134172f, -0.19134172f, -0.46193977f, -0.46193977f, -0.19134172f, 0.19134172f, 0.46193977f},
    {0.41573481f, -0.09754516f, -0.49039264f, -0.27778512f, 0.27778512f, 0.49039264f, 0.09754516f, -0.41573481f},
    {0.35355339f, -0.35355339f, -0.35355339f, 0.35355339f, 0.35355339f, -0.35355339f, -0.35355339f, 0.35355339f},
    {0.27778512f, -0.49039264f, 0.09754516f, 0.41573481f, -0.41573481f, -0.09754516f, 0.49039264f, -0.27778512f},
    {0.19134172f, -0.46193977f, 0.46193977f, -0.19134172f, -0.19134172f, 0.46193977f, -0.46193977f, 0.19134172f},
    {0.09754516f, -0.27778512f, 0.41573481f, -0.49039264f, 0.49039264f, -0.41573481f, 0.27778512f, -0.09754516f}};
__global__ void dct8x8(const float* in, float* out, int width) {
  __shared__ float half[8][8];
  const int x = threadIdx.x, y = threadIdx.y, base = blockIdx.y * 8 * width + blockIdx.x * 8;
  float s = 0;
  for (int i = 0; i < 8; i++) s += in[base + y * width + i] * kCos[x][i];
  half[y][x] = s;
  __syncthreads();
  s = 0;
  for (int i = 0; i < 8; i++) s += half[i][x] * kCos[y][i];
  out[base + y * width + x] = s;
}

__global__ void fft_stage(const float2* in, float2* out, const float2* twiddle, int n, int half) {  // Stockham, radix 2
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n / 2) return;
  const int k = i % half;
  const float2 a = in[i], b = in[i + n / 2], w = twiddle[k * (n / 2 / half)];
  const float2 t = make_float2(b.x * w.x - b.y * w.y, b.x * w.y + b.y * w.x);
  const int j = (i - k) * 2 + k;
  out[j] = make_float2(a.x + t.x, a.y + t.y);
  out[j + half] = make_float2(a.x - t.x, a.y - t.y);
}

template <class T>
__global__ void matmul(const T* a, const T* b, T* c, int m, int k, int n) {
  const int row = blockIdx.y * blockDim.y + threadIdx.y, col = blockIdx.x * blockDim.x + threadIdx.x;
  if (row >= m || col >= n) return;
  T sum = 0;
  for (int i = 0; i < k; i++) sum += a[row * k + i] * b[i * n + col];
  c[row * n + col] = sum;
}

struct Body { double x, y, z, m; };
__global__ void nbody(const Body* p, double* ax, double* ay, double* az, int n, double soft) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  double x = 0, y = 0, z = 0;
  for (int j = 0; j < n; j++) {
    const double dx = p[j].x - p[i].x, dy = p[j].y - p[i].y, dz = p[j].z - p[i].z;
    const double r2 = dx * dx + dy * dy + dz * dz + soft, inverse = 1.0 / sqrt(r2);
    const double f = p[j].m * inverse * inverse * inverse;
    x += dx * f, y += dy * f, z += dz * f;
  }
  ax[i] = x, ay[i] = y, az[i] = z;
}

__global__ void haar(const float* in, float* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n / 2) return;
  out[i] = (in[2 * i] + in[2 * i + 1]) * 0.70710678f;
  out[n / 2 + i] = (in[2 * i] - in[2 * i + 1]) * 0.70710678f;
}

// Many tridiagonal systems, one per thread, interleaved, by the Thomas algorithm.
__global__ void thomas(const double* a, const double* b, const double* c, double* d, double* work, int n, int systems) {
  const int s = blockIdx.x * blockDim.x + threadIdx.x;
  if (s >= systems) return;
  work[s] = c[s] / b[s];
  d[s] = d[s] / b[s];
  for (int i = 1; i < n; i++) {
    const int p = i * systems + s, q = p - systems;
    const double m = 1.0 / (b[p] - a[p] * work[q]);
    work[p] = c[p] * m;
    d[p] = (d[p] - a[p] * d[q]) * m;
  }
  for (int i = n - 2; i >= 0; i--) d[i * systems + s] -= work[i * systems + s] * d[(i + 1) * systems + s];
}

__global__ void layer(const float* in, float* out, const float* weights, const float* bias, int batch, int inputs, int outputs) {
  DYNAMIC_SHARED(float, row);
  const int o = blockIdx.x * blockDim.x + threadIdx.x, b = blockIdx.y;
  for (int i = threadIdx.x; i < inputs; i += blockDim.x) row[i] = in[b * inputs + i];
  __syncthreads();
  if (o >= outputs) return;
  float s = bias[o];
  for (int i = 0; i < inputs; i++) s += weights[o * inputs + i] * row[i];
  out[b * outputs + o] = tanhf(s);
}

__global__ void functions_f32(const float* in, float* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const float x = in[i], p = fabsf(x) + 0.01f;
  float* r = out + 16 * i;
  r[0] = sinf(x), r[1] = cosf(x), r[2] = expf(x * 0.1f), r[3] = logf(p), r[4] = powf(p, 1.3f), r[5] = atan2f(x, p + 1), r[6] = tanhf(x), r[7] = rsqrtf(p);
  r[8] = floorf(x) + ceilf(x * 3), r[9] = fmodf(x, 0.7f), r[10] = erff(x), r[11] = cbrtf(x), r[12] = log2f(p), r[13] = exp2f(x * 0.1f), r[14] = asinf(x / (p + 1)),
  r[15] = fminf(x, fmaxf(p, 2.0f)) + truncf(x) + rintf(x * 2);
}
__global__ void functions_f64(const double* in, double* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const double x = in[i], p = fabs(x) + 0.01;
  double* r = out + 16 * i;
  r[0] = sin(x), r[1] = cos(x), r[2] = exp(x * 0.1), r[3] = log(p), r[4] = pow(p, 1.3), r[5] = atan2(x, p + 1), r[6] = tanh(x), r[7] = sqrt(p);
  r[8] = floor(x) + ceil(x * 3), r[9] = fmod(x, 0.7), r[10] = erf(x), r[11] = cbrt(x), r[12] = log10(p), r[13] = sinh(x * 0.1), r[14] = acos(x / (p + 1)),
  r[15] = fmin(x, fmax(p, 2.0)) + trunc(x) + rint(x * 2) + hypot(x, p);
}

int main() {
  for (int n : {1, 3, 64, 1001, 50000}) {
    Random r(n);
    Buffer<float> price(make<float>(n, [&](size_t) { return 5 + 25 * r.uniform(); })), strike(make<float>(n, [&](size_t) { return 1 + 99 * r.uniform(); }));
    Buffer<float> years(make<float>(n, [&](size_t) { return 0.25f + 9.75f * r.uniform(); })), call(n), put(n);
    for (int i = 0; i < 4; i++) LAUNCH(black_scholes, 9, 128, call, put, price, strike, years, 0.02f, 0.3f, n);
    save(at("black_scholes_call", n), call.get(), 1e-5, true);
    save(at("black_scholes_put", n), put.get(), 1e-5, true);
    Buffer<float> x(make<float>(n, [&](size_t i) { return (r.uniform() - 0.5f) * (i % 3 ? 20 : 2); })), y(16 * n);
    Buffer<double> dx(make<double>(n, [&](size_t i) { return (r.uniform() - 0.5) * (i % 3 ? 20 : 2); })), dy(16 * n);
    for (int i = 0; i < 2; i++) {
      LAUNCH(functions_f32, blocks_for(n, 128), 128, x, y, n);
      LAUNCH(functions_f64, blocks_for(n, 128), 128, dx, dy, n);
    }
    save(at("functions_f32", n), y.get(), 1e-6, true);
    save(at("functions_f64", n), dy.get(), 1e-14, true);
  }
  for (int blocks : {1, 5, 40}) {
    Buffer<unsigned> inside(blocks * 64);
    for (int i = 0; i < 3; i++) LAUNCH(monte_carlo_pi, blocks, 64, inside, 300 + 100 * i);
    // x*x + y*y may be fused, which can move a point on the circle, so this is only exact without fusing.
    std::vector<unsigned> h = inside.get();
    save(at("monte_carlo_pi", blocks), std::vector<double>(h.begin(), h.end()), 1e-2);
  }
  const int images[][2] = {{8, 8}, {8, 40}, {64, 64}, {120, 200}};
  for (auto [rows, cols] : images) {
    Random r(rows * cols);
    Buffer<float> in(make<float>(rows * cols, [&](size_t) { return float(r.below(256) - 128); })), out(rows * cols);
    for (int i = 0; i < 3; i++) LAUNCH(dct8x8, dim3(cols / 8, rows / 8), dim3(8, 8), in, out, cols);
    save(at("dct8x8", rows, cols), out.get(), 1e-3);
  }
  for (int n : {2, 4, 16, 256, 1024, 32768}) {
    Random r(n);
    Buffer<float2> a(make<float2>(n, [&](size_t) { const float x = r.uniform(); return make_float2(x, r.uniform()); })), b(n);
    Buffer<float2> twiddle(make<float2>(n / 2, [&](size_t i) { const double t = -2 * 3.14159265358979323846 * double(i) / n; return make_float2(float(std::cos(t)), float(std::sin(t))); }));
    for (int repeat = 0; repeat < 3; repeat++) {
      float2 *from = a, *to = b;
      for (int half = 1; half < n; half *= 2) {
        LAUNCH(fft_stage, blocks_for(n / 2, 64), 64, from, to, twiddle, n, half);
        std::swap(from, to);
      }
      std::vector<float2> out(n);
      CUDA(cudaMemcpy(out.data(), from, n * sizeof(float2), cudaMemcpyDeviceToHost));
      save(at("fft", n, repeat), std::vector<float>(&out[0].x, &out[0].x + 2 * n), 1e-3 * (repeat + 1) * (n > 1000 ? 10 : 1));
      const std::vector<float2> next = make<float2>(n, [&](size_t i) { return make_float2(out[i].x / float(n), -out[i].y / float(n)); });
      a.set(next);
    }
  }
  const int shapes[][3] = {{1, 1, 1}, {1, 5, 1}, {3, 1, 4}, {7, 5, 3}, {16, 16, 16}, {33, 65, 17}, {64, 1, 64}, {1, 200, 100}, {100, 64, 1}, {130, 129, 131}, {192, 192, 192}};
  for (auto [m, k, n] : shapes) {
    Random r(m + 100 * k + 10000 * n);
    Buffer<float> a(make<float>(m * k, [&](size_t) { return r.uniform() - 0.5f; })), b(make<float>(k * n, [&](size_t) { return r.uniform(); })), c(m * n);
    Buffer<double> da(make<double>(m * k, [&](size_t) { return r.uniform() - 0.5; })), db(make<double>(k * n, [&](size_t) { return r.uniform(); })), dc(m * n);
    Buffer<int> ia(make<int>(m * k, [&](size_t) { return int(r.next()); })), ib(make<int>(k * n, [&](size_t) { return int(r.next()); })), ic(m * n);
    const dim3 grid(blocks_for(n, 16), blocks_for(m, 8)), block(16, 8);
    for (int i = 0; i < 3; i++) {
      LAUNCH(matmul, grid, block, (const float*)a, (const float*)b, c.p, m, k, n);
      LAUNCH(matmul, grid, block, (const double*)da, (const double*)db, dc.p, m, k, n);
      LAUNCH(matmul, grid, block, (const unsigned*)ia.p, (const unsigned*)ib.p, (unsigned*)ic.p, m, k, n);
    }
    save(at("matmul_f32", m, k, n), c.get(), 2e-6);
    save(at("matmul_f64", m, k, n), dc.get(), 1e-14);
    save(at("matmul_i32", m, k, n), ic.get());
  }
  for (int n : {1, 2, 31, 500}) {
    Random r(n);
    Buffer<Body> p(make<Body>(n, [&](size_t) { const double x = r.uniform(), y = r.uniform(), z = r.uniform(); return Body{x, y, z, r.uniform() + 0.5}; }));
    Buffer<double> x(n), y(n), z(n);
    for (int i = 0; i < 3; i++) LAUNCH(nbody, blocks_for(n, 32), 32, p, x, y, z, n, 0.01);
    save(at("nbody_x", n), x.get(), 1e-11);
    save(at("nbody_y", n), y.get(), 1e-11);
    save(at("nbody_z", n), z.get(), 1e-11);
    Buffer<double> a(make<double>(40 * n, [&](size_t) { return r.uniform(); })), b(make<double>(40 * n, [&](size_t) { return 3 + r.uniform(); }));
    Buffer<double> c(make<double>(40 * n, [&](size_t) { return r.uniform(); })), d(make<double>(40 * n, [&](size_t) { return r.uniform(); })), work(40 * n);
    for (int i = 0; i < 3; i++) LAUNCH(thomas, blocks_for(n, 64), 64, a, b, c, d, work, 40, n);
    save(at("thomas", n), d.get(), 1e-13);
  }
  for (int n : {2, 64, 4096}) {
    Random r(n);
    Buffer<float> a(make<float>(n, [&](size_t) { return r.uniform(); })), b(a.get());
    for (int m = n; m > 1; m /= 2) {
      LAUNCH(haar, blocks_for(m / 2, 128), 128, a, b, m);
      CUDA(cudaMemcpy(a, b, m * sizeof(float), cudaMemcpyDeviceToDevice));
    }
    save(at("haar", n), a.get(), 1e-5);
  }
  const int nets[][4] = {{1, 1, 1, 1}, {3, 10, 7, 2}, {16, 100, 50, 10}, {50, 784, 128, 10}};
  for (auto [batch, inputs, hidden, outputs] : nets) {
    Random r(batch * inputs);
    auto random = [&](int n) { return make<float>(n, [&](size_t) { return (r.uniform() - 0.5f) * 0.4f; }); };
    Buffer<float> x(random(batch * inputs)), w1(random(inputs * hidden)), b1(random(hidden)), w2(random(hidden * outputs)), b2(random(outputs)), h(batch * hidden), y(batch * outputs);
    for (int i = 0; i < 3; i++) {
      LAUNCH_SHARED(inputs * sizeof(float), layer, dim3(blocks_for(hidden, 32), batch), 32, x, h, w1, b1, batch, inputs, hidden);
      LAUNCH_SHARED(hidden * sizeof(float), layer, dim3(blocks_for(outputs, 32), batch), 32, h, y, w2, b2, batch, hidden, outputs);
    }
    save(at("network", batch, inputs, hidden), y.get(), 1e-5, true);
  }
  return finish();
}
