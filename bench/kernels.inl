// Kernel bodies, one GPU thread each: the same text is CUDA C++ for ghostwarp (kernels.cu) and OpenCL C for pocl (kernels.cl).
// The includer defines FUNCTION, GLOBAL (address space of buffers) and the math functions.
FUNCTION void triad_body(int i, GLOBAL float* a, GLOBAL const float* b, GLOBAL const float* c, float s) { a[i] = b[i] + s * c[i]; }

FUNCTION void mandelbrot_body(int i, GLOBAL int* out, int w, int h, int limit) {
  float cx = -2.0f + 3.0f * (float)(i % w) / (float)w, cy = -1.25f + 2.5f * (float)(i / w) / (float)h;
  float x = 0, y = 0;
  int n = 0;
  while (n < limit) {
    float x2 = x * x, y2 = y * y;
    if (x2 + y2 > 4.0f) break;
    y = 2 * x * y + cy;
    x = x2 - y2 + cx;
    n++;
  }
  out[i] = n;
}

FUNCTION void nbody_body(int i, GLOBAL const float* p, GLOBAL float* f, int n) {
  float px = p[4 * i], py = p[4 * i + 1], pz = p[4 * i + 2], ax = 0, ay = 0, az = 0;
  for (int j = 0; j < n; j++) {
    float dx = p[4 * j] - px, dy = p[4 * j + 1] - py, dz = p[4 * j + 2] - pz;
    float r2 = dx * dx + dy * dy + dz * dz + 0.01f;
    float ir = 1.0f / SQRTF(r2);
    float s = p[4 * j + 3] * ir * ir * ir;
    ax += dx * s;
    ay += dy * s;
    az += dz * s;
  }
  f[4 * i] = ax;
  f[4 * i + 1] = ay;
  f[4 * i + 2] = az;
  f[4 * i + 3] = 0;
}

FUNCTION void jacobi_body(int i, GLOBAL const float* u, GLOBAL float* v, int w, int h) {
  int x = i % w, y = i / w;
  if (x == 0 || y == 0 || x == w - 1 || y == h - 1) {
    v[i] = u[i];
    return;
  }
  v[i] = 0.25f * (u[i - 1] + u[i + 1] + u[i - w] + u[i + w]);
}

FUNCTION void matmul_body(int i, GLOBAL const float* a, GLOBAL const float* b, GLOBAL float* c, int n) {
  int x = i % n, y = i / n;
  float s = 0;
  for (int k = 0; k < n; k++) s += a[y * n + k] * b[k * n + x];
  c[i] = s;
}

FUNCTION float normal_distribution(float d) {
  float k = 1.0f / (1.0f + 0.2316419f * FABSF(d));
  float c = 0.39894228f * EXPF(-0.5f * d * d) * (k * (0.31938153f + k * (-0.356563782f + k * (1.781477937f + k * (-1.821255978f + k * 1.330274429f)))));
  return d > 0 ? 1.0f - c : c;
}

FUNCTION void black_scholes_body(int i, GLOBAL const float* S, GLOBAL const float* X, GLOBAL const float* T, GLOBAL float* call, GLOBAL float* put) {
  float root = SQRTF(T[i]), d1 = (LOGF(S[i] / X[i]) + (0.02f + 0.5f * 0.3f * 0.3f) * T[i]) / (0.3f * root), d2 = d1 - 0.3f * root;
  float a = normal_distribution(d1), b = normal_distribution(d2), discount = EXPF(-0.02f * T[i]);
  call[i] = S[i] * a - X[i] * discount * b;
  put[i] = X[i] * discount * (1.0f - b) - S[i] * (1.0f - a);
}

FUNCTION void collatz_body(int i, GLOBAL int* out) {
  unsigned v = (unsigned)i * 2654435761u >> 8 | 1u;
  int n = 0;
  while (v != 1u && n < 1000) {
    v = (v & 1u) ? 3u * v + 1u : v >> 1;
    n++;
  }
  out[i] = n;
}

FUNCTION void spmv_body(int i, GLOBAL const int* row, GLOBAL const int* column, GLOBAL const float* value, GLOBAL const float* x, GLOBAL float* y) {
  float s = 0;
  for (int k = row[i]; k < row[i + 1]; k++) s += value[k] * x[column[k]];
  y[i] = s;
}

FUNCTION void axpy_body(int i, GLOBAL float* y, GLOBAL const float* x, float a) { y[i] = y[i] + a * x[i]; }
FUNCTION void affine_body(int i, GLOBAL float* y, GLOBAL const float* x, float a, float b) { y[i] = x[i] * a + b; }
FUNCTION void decay_body(int i, GLOBAL float* x) { x[i] = x[i] * 0.5f; }
