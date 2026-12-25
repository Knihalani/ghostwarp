// The kernels as a CUDA programmer writes them: input of the engine. No NVIDIA headers needed.
#define DEVICE __attribute__((device))
#define FUNCTION DEVICE __attribute__((always_inline)) static inline
#define GLOBAL
#define KERNEL extern "C" __attribute__((global)) void
extern "C" DEVICE float __nv_expf(float);  // from libdevice in CUDA; the engine has its own
extern "C" DEVICE float __nv_logf(float);
#define EXPF __nv_expf
#define LOGF __nv_logf
#define SQRTF __nvvm_sqrt_rn_f
#define FABSF __builtin_fabsf
#include "kernels.inl"

FUNCTION int thread() { return (int)__nvvm_read_ptx_sreg_tid_x(); }
FUNCTION int threads() { return (int)__nvvm_read_ptx_sreg_ntid_x(); }
FUNCTION int block() { return (int)__nvvm_read_ptx_sreg_ctaid_x(); }
FUNCTION int index() { return block() * threads() + thread(); }

KERNEL null_kernel() {}
KERNEL triad(float* a, const float* b, const float* c, float s) { triad_body(index(), a, b, c, s); }
KERNEL mandelbrot(int* out, int w, int h, int limit) { mandelbrot_body(index(), out, w, h, limit); }
KERNEL nbody(const float* p, float* f, int n) { nbody_body(index(), p, f, n); }
KERNEL jacobi(const float* u, float* v, int w, int h) { jacobi_body(index(), u, v, w, h); }
KERNEL matmul(const float* a, const float* b, float* c, int n) { matmul_body(index(), a, b, c, n); }
KERNEL black_scholes(const float* S, const float* X, const float* T, float* call, float* put) { black_scholes_body(index(), S, X, T, call, put); }
KERNEL collatz(int* out) { collatz_body(index(), out); }
KERNEL spmv(const int* row, const int* column, const float* value, const float* x, float* y) { spmv_body(index(), row, column, value, x, y); }
KERNEL histogram(const unsigned* data, unsigned* bins) { __atomic_fetch_add(&bins[data[index()] & 255u], 1u, __ATOMIC_RELAXED); }
KERNEL axpy(float* y, const float* x, float a) { axpy_body(index(), y, x, a); }
KERNEL affine(float* y, const float* x, float a, float b) { affine_body(index(), y, x, a, b); }
KERNEL decay(float* x) { decay_body(index(), x); }

// Sum of a block by a tree in shared memory, then one atomic addition: barriers in a loop.
KERNEL reduce(const int* data, int* sum) {
  __attribute__((shared)) int s[256];
  int t = thread();
  s[t] = data[index()];
  __nvvm_bar_sync(0);
  for (int half = threads() / 2; half > 0; half /= 2) {
    if (t < half) s[t] += s[t + half];
    __nvvm_bar_sync(0);
  }
  if (t == 0) __atomic_fetch_add(sum, s[0], __ATOMIC_RELAXED);
}
