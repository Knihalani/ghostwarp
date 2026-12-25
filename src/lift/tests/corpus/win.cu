// Windows with a radius fixed in the source: the compiler unrolls them completely, and simplifies every copy of a clamp on its own.
#include <cuda_runtime.h>
#define GX (blockIdx.x * blockDim.x + threadIdx.x)
#define GY (blockIdx.y * blockDim.y + threadIdx.y)
#define K(n) extern "C" __global__ void n
#define CLAMPED(R, BODY) const int x = GX, y = GY; if (x >= w || y >= h) return; \
  for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) { const int yy = min(max(y + dy, 0), h - 1), xx = min(max(x + dx, 0), w - 1); BODY; }
#define SKIPPED(R, BODY) const int x = GX, y = GY; if (x >= w || y >= h) return; \
  for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) { const int yy = y + dy, xx = x + dx; if (xx >= 0 && xx < w && yy >= 0 && yy < h) { BODY; } }
K(w_box3)(const float *a, float *b, int w, int h) { float s = 0; CLAMPED(1, s += a[yy * w + xx]) b[y * w + x] = s / 9; }
K(w_box5)(const float *a, float *b, int w, int h) { float s = 0; CLAMPED(2, s += a[yy * w + xx]) b[y * w + x] = s / 25; }
K(w_box7)(const float *a, float *b, int w, int h) { float s = 0; CLAMPED(3, s += a[yy * w + xx]) b[y * w + x] = s / 49; }
K(w_box15)(const float *a, float *b, int w, int h) { float s = 0; CLAMPED(7, s += a[yy * w + xx]) b[y * w + x] = s / 225; }
K(w_dilate3)(const float *a, float *b, int w, int h) { float s = -INFINITY; CLAMPED(1, s = fmaxf(s, a[yy * w + xx])) b[y * w + x] = s; }
K(w_erode11)(const unsigned char *a, int *b, int w, int h) { int s = 255; CLAMPED(5, s = min(s, (int)a[yy * w + xx])) b[y * w + x] = s; }
K(w_skip3)(const int *a, int *b, int w, int h) { int s = 0; SKIPPED(1, s += a[yy * w + xx]) b[y * w + x] = s; }
K(w_skip5)(const int *a, int *b, int w, int h) { int s = 0; SKIPPED(2, s += a[yy * w + xx]) b[y * w + x] = s; }
K(w_skip9)(const float *a, float *b, int w, int h) { float s = 0; SKIPPED(4, s += a[yy * w + xx]) b[y * w + x] = s; }
K(w_conv5)(const float *a, const float *k, float *b, int w, int h) { float s = 0; CLAMPED(2, s += k[(dy + 2) * 5 + dx + 2] * a[yy * w + xx]) b[y * w + x] = s; }
K(w_conv9)(const float *a, const float *k, float *b, int w, int h) { float s = 0; CLAMPED(4, s += k[(dy + 4) * 9 + dx + 4] * a[yy * w + xx]) b[y * w + x] = s; }
K(w_lit3)(const float *a, float *b, int w, int h) { float s = 0; CLAMPED(1, s += (dy ? 0.25f : 0.5f) * (dx ? 0.25f : 0.5f) * a[yy * w + xx]) b[y * w + x] = s; }
