// The discrete Fourier transform by its definition: n sums of n terms. There is no such program in toolkit/examples; the kernel is the textbook one.
#include "engine.h"
using namespace headline;

__global__ void dft(const float2* x, float2* y, unsigned n) {
  const unsigned i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  float re = 0, im = 0;
  for (unsigned k = 0; k < n; k++) {
    const float angle = -2.0f * 3.14159265358979f * float((i * k) % n) / float(n);
    const float c = cosf(angle), s = sinf(angle);
    re += x[k].x * c - x[k].y * s;
    im += x[k].x * s + x[k].y * c;
  }
  y[i].x = re;
  y[i].y = im;
}

int main(int argc, char** argv) {
  const Options o(argc, argv);
  Problem p = make_problem("dft", o.size);
  const unsigned n = unsigned(p.n), block = 128;
  float2 *x = on_device<float2>(n), *y = on_device<float2>(n);
  upload(x, p.in[0]);
  return run_on_engine(p, o, [&] { touch(x, p.in[0]); }, [=] { dft<<<(n + block - 1) / block, block>>>(x, y, n); }, y);
}
