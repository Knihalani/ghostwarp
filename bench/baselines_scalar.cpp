// The reference: every GPU thread in turn, compiled without vectorisation and without floating-point liberties.
#include "baselines.h"

#include <cmath>
#include <utility>

#define FUNCTION static inline
#define GLOBAL
#define EXPF std::exp
#define LOGF std::log
#define SQRTF std::sqrt
#define FABSF std::fabs
#include "kernels.inl"

namespace bench::scalar {

void triad(float* a, const float* b, const float* c, float s, int n) {
  for (int i = 0; i < n; ++i) triad_body(i, a, b, c, s);
}
void mandelbrot(int* out, int w, int h, int limit) {
  for (int i = 0; i < w * h; ++i) mandelbrot_body(i, out, w, h, limit);
}
void nbody(const float* p, float* f, int n) {
  for (int i = 0; i < n; ++i) nbody_body(i, p, f, n);
}
void jacobi(float* u, float* v, int w, int h, int steps) {
  for (int s = 0; s < steps; ++s, std::swap(u, v))
    for (int i = 0; i < w * h; ++i) jacobi_body(i, u, v, w, h);
}
void matmul(const float* a, const float* b, float* c, int n) {
  for (int i = 0; i < n * n; ++i) matmul_body(i, a, b, c, n);
}
void black_scholes(const float* S, const float* X, const float* T, float* call, float* put, int n) {
  for (int i = 0; i < n; ++i) black_scholes_body(i, S, X, T, call, put);
}
void collatz(int* out, int n) {
  for (int i = 0; i < n; ++i) collatz_body(i, out);
}
void spmv(const int* row, const int* column, const float* value, const float* x, float* y, int n) {
  for (int i = 0; i < n; ++i) spmv_body(i, row, column, value, x, y);
}
void histogram(const unsigned* data, unsigned* bins, int n) {
  for (int i = 0; i < n; ++i) ++bins[data[i] & 255u];
}
void reduce(const int* data, int* sum, int n) {
  unsigned s = unsigned(*sum);
  for (int i = 0; i < n; ++i) s += unsigned(data[i]);
  *sum = int(s);
}
void axpy(float* y, const float* x, const float* a, int n, int steps) {
  for (int s = 0; s < steps; ++s)
    for (int i = 0; i < n; ++i) axpy_body(i, y, x, a[s]);
}
void affine(float* y, const float* x, const float* a, const float* b, int n, int steps) {
  for (int s = 0; s < steps; ++s)
    for (int i = 0; i < n; ++i) affine_body(i, y, s ? y : x, a[s], b[s]);
}
void decay(float* x, int n, int steps) {
  for (int s = 0; s < steps; ++s)
    for (int i = 0; i < n; ++i) decay_body(i, x);
}

}  // namespace bench::scalar
