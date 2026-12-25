// The same kernels for pocl.
#define FUNCTION static inline
#define GLOBAL global
#define EXPF exp
#define LOGF log
#define SQRTF sqrt
#define FABSF fabs
#include "kernels.inl"
#define I (int)get_global_id(0)
kernel void null_kernel() {}
kernel void triad(global float* a, global const float* b, global const float* c, float s) { triad_body(I, a, b, c, s); }
kernel void mandelbrot(global int* out, int w, int h, int limit) { mandelbrot_body(I, out, w, h, limit); }
kernel void nbody(global const float* p, global float* f, int n) { nbody_body(I, p, f, n); }
kernel void jacobi(global const float* u, global float* v, int w, int h) { jacobi_body(I, u, v, w, h); }
kernel void matmul(global const float* a, global const float* b, global float* c, int n) { matmul_body(I, a, b, c, n); }
kernel void black_scholes(global const float* S, global const float* X, global const float* T, global float* call, global float* put) { black_scholes_body(I, S, X, T, call, put); }
kernel void collatz(global int* out) { collatz_body(I, out); }
kernel void spmv(global const int* row, global const int* column, global const float* value, global const float* x, global float* y) { spmv_body(I, row, column, value, x, y); }
kernel void histogram(global const unsigned* data, global unsigned* bins) { atomic_inc(&bins[data[I] & 255u]); }
kernel void axpy(global float* y, global const float* x, float a) { axpy_body(I, y, x, a); }
kernel void affine(global float* y, global const float* x, float a, float b) { affine_body(I, y, x, a, b); }
kernel void decay(global float* x) { decay_body(I, x); }
kernel void reduce(global const int* data, global int* sum) {
  local int s[256];
  int t = get_local_id(0);
  s[t] = data[I];
  barrier(CLK_LOCAL_MEM_FENCE);
  for (int h = get_local_size(0) / 2; h > 0; h /= 2) {
    if (t < h) s[t] += s[t + h];
    barrier(CLK_LOCAL_MEM_FENCE);
  }
  if (t == 0) atomic_add(sum, s[0]);
}
