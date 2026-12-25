// Kernels for pass_test.cpp, which reads the PTX:
//   clang++-18 -x cuda --cuda-device-only -nocudainc -nocudalib --cuda-gpu-arch=sm_70 -O2 -S programs.cu -o programs.ptx
#define __global__ __attribute__((global))
#define __device__ __attribute__((device))
struct float2 { float x, y; };

__device__ static int gx() { return __nvvm_read_ptx_sreg_ctaid_x() * __nvvm_read_ptx_sreg_ntid_x() + __nvvm_read_ptx_sreg_tid_x(); }
__device__ static int gy() { return __nvvm_read_ptx_sreg_ctaid_y() * __nvvm_read_ptx_sreg_ntid_y() + __nvvm_read_ptx_sreg_tid_y(); }

extern "C" __global__ void product(const float* a, const float* b, float* c, int n) {
  const int i = gy(), j = gx();
  if (i >= n || j >= n) return;
  float s = 0;
  for (int k = 0; k < n; k++) s = __nvvm_fma_rn_f(a[i * n + k], b[k * n + j], s);
  c[i * n + j] = s;
}

// Almost a matrix product.
extern "C" __global__ void product_without_diagonal(const float* a, const float* b, float* c, int n) {
  const int i = gy(), j = gx();
  if (i >= n || j >= n) return;
  float s = 0;
  for (int k = 0; k < n; k++)
    if (a[k * n + k] > 0) s = __nvvm_fma_rn_f(a[i * n + k], b[k * n + j], s);
  c[i * n + j] = s;
}

extern "C" __global__ void fourier(const float2* x, float2* y, int n) {
  const int i = gx();
  if (i >= n) return;
  float re = 0, im = 0;
  for (int k = 0; k < n; k++) {
    const float angle = -6.283185307179586f * float((long long)(i) * k % n) / float(n);
    const float c = __nvvm_cos_approx_f(angle), s = __nvvm_sin_approx_f(angle);
    re += x[k].x * c - x[k].y * s;
    im += x[k].x * s + x[k].y * c;
  }
  y[i].x = re;
  y[i].y = im;
}

extern "C" __global__ void histogram(const unsigned char* data, int* counts, int n) {
  const int i = gx();
  if (i < n) __nvvm_atom_add_gen_i(&counts[data[i]], 1);
}
