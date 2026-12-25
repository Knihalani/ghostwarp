// baselines.h - the competition. scalar: one thread, one instruction at a time, the reference for correctness. tuned: what a performance engineer writes
// for this CPU with OpenMP and vectors; where two versions win at different sizes, both exist.
#pragma once

#define BENCH_COMMON_BASELINES                                                                                        \
  void triad(float* a, const float* b, const float* c, float s, int n);                                                \
  void mandelbrot(int* out, int w, int h, int limit);                                                                  \
  void nbody(const float* p, float* f, int n);                                                                         \
  void jacobi(float* u, float* v, int w, int h, int steps); /* the result is in v if steps is odd, else in u */        \
  void matmul(const float* a, const float* b, float* c, int n);                                                        \
  void black_scholes(const float* S, const float* X, const float* T, float* call, float* put, int n);                  \
  void collatz(int* out, int n);                                                                                       \
  void spmv(const int* row, const int* column, const float* value, const float* x, float* y, int n);                   \
  void histogram(const unsigned* data, unsigned* bins, int n);                                                         \
  void reduce(const int* data, int* sum, int n);                                                                       \
  void axpy(float* y, const float* x, const float* a, int n, int steps); /* one pass over the arrays per step, as the launches do */ \
  void affine(float* y, const float* x, const float* a, const float* b, int n, int steps);                             \
  void decay(float* x, int n, int steps);

namespace bench::scalar {
BENCH_COMMON_BASELINES
}

namespace bench::tuned {
BENCH_COMMON_BASELINES
void empty_region();                                                      // the cost of waking all threads
void triad_streaming(float* a, const float* b, const float* c, float s, int n);  // stores that bypass the cache
void jacobi_streaming(float* u, float* v, int w, int h, int steps);
void jacobi_tiled(float* u, float* v, int w, int h, int steps);           // several steps per tile that fits into L2
void axpy_one_thread(float* y, const float* x, const float* a, int n, int steps);
void affine_fused(float* y, const float* x, const float* a, const float* b, int n, int steps);  // all steps in one pass
void decay_ftz(float* x, int n, int steps);                               // subnormals count as zero: other bits, honest name
}  // namespace bench::tuned
