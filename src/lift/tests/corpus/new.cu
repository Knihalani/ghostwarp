// Kernels for the second round: generalised transforms, more number formats and semirings, windows with borders, recurrences,
// scattered updates. Every one is O(threads x something) as written and must lift.
#include <cuda_runtime.h>
#define K(n) extern "C" __global__ void n
#define GX (blockIdx.x * blockDim.x + threadIdx.x)
#define GY (blockIdx.y * blockDim.y + threadIdx.y)
#define PI 3.14159265358979f
// ---------------------------------------------------------------- Fourier sums
K(hartley)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < n; k++) { float a = 2.0f * PI * (float)(i * k % n) / n; s += x[k] * cosf(a) + x[k] * sinf(a); } y[i] = s; }
K(dft_diagonal)(const float *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PI * (float)(i * k % n) / n, c = cosf(a), s = sinf(a); re += x[k] * c - x[k] * s; im += x[k] * s + x[k] * c; } X[i] = make_float2(re, im); }
K(dft_long)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PI * (float)((long long)i * k % n) / n, c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i] = make_float2(re, im); }
K(dct2)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < n; k++) s += x[k] * cosf(PI / n * (k + 0.5f) * i); y[i] = s; }
K(power_spectrum)(const float2 *x, float *p, unsigned n) { unsigned i = GX; if (i >= n) return; float re = 0, im = 0; for (unsigned k = 0; k < n; k++) { float a = -2.0f * PI * (float)((i * k) % n) / (float)n, c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } p[i] = re * re + im * im; }
K(dft_padded)(const float *x, float2 *X, int nin, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < nin; k++) { float a = -2.0f * PI * (float)(i * k % n) / n; re += x[k] * cosf(a); im += x[k] * sinf(a); } X[i].x = re; X[i].y = im; }
K(dft_batch)(const float2 *x, float2 *X, int n, int rows) { int i = GX, r = GY; if (i >= n || r >= rows) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PI * (float)(i * k % n) / n, c = cosf(a), s = sinf(a); float2 v = x[r * n + k]; re += v.x * c - v.y * s; im += v.x * s + v.y * c; } X[r * n + i] = make_float2(re, im); }
K(dft_zoom)(const float2 *x, float2 *X, int n, int m, float step) { int i = GX; if (i >= m) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = step * (float)(i * k), c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i] = make_float2(re, im); }
K(dft_sloppy_pi)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * 3.14159f * (float)(i * k) / n, c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i] = make_float2(re, im); }
K(cos_only)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < n; k++) s += x[k] * cosf(2 * PI * (float)(i * k % n) / n); y[i] = s; }
// ---------------------------------------------------------------- matrix products over other semirings and formats
K(minplus_f32)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 1e30f; for (int k = 0; k < n; k++) s = fminf(s, A[i * n + k] + B[k * n + j]); C[i * n + j] = s; }
K(minplus_lt)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = C[i * n + j]; for (int k = 0; k < n; k++) { float t = A[i * n + k] + B[k * n + j]; if (t < s) s = t; } C[i * n + j] = s; }
K(maxplus_macro)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = -1e30f; for (int k = 0; k < n; k++) { float t = A[i * n + k] + B[k * n + j]; s = s > t ? s : t; } C[i * n + j] = s; }
K(minplus_i32)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0x3fffffff; for (int k = 0; k < n; k++) { int t = A[i * n + k] + B[k * n + j]; if (t < s) s = t; } C[i * n + j] = s; }
K(mm_s8)(const signed char *A, const signed char *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += (int)A[i * n + k] * (int)B[k * n + j]; C[i * n + j] = s; }
K(mm_u8s8)(const unsigned char *A, const signed char *B, int *C, int m, int n, int p) { int i = GY, j = GX; if (i >= m || j >= n) return; int s = C[i * n + j]; for (int k = 0; k < p; k++) s += (int)A[i * p + k] * (int)B[k * n + j]; C[i * n + j] = s; }
K(mm_u8_t)(const unsigned char *A, const unsigned char *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += (int)A[i * n + k] * (int)B[j * n + k]; C[i * n + j] = s; }
K(mm_f64acc)(const float *A, const float *B, double *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; double s = 0; for (int k = 0; k < n; k++) s += (double)A[i * n + k] * (double)B[k * n + j]; C[i * n + j] = s; }
K(mm_relu)(const float *A, const float *B, const float *bias, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; s += bias[j]; C[i * n + j] = s > 0 ? s : 0; }
K(mm_s8_requant)(const signed char *A, const signed char *B, float *C, int n, float scale) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += (int)A[i * n + k] * (int)B[k * n + j]; C[i * n + j] = fminf(fmaxf((float)s * scale, -128.0f), 127.0f); }
// ---------------------------------------------------------------- windows
K(dilate_f32)(const float *a, float *b, int w, int h, int r) { int x = GX, y = GY; if (x < r || y < r || x >= w - r || y >= h - r) return; float m = -INFINITY; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) m = fmaxf(m, a[(y + dy) * w + x + dx]); b[y * w + x] = m; }
K(erode_clamp)(const float *a, float *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; float m = 1e30f; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = min(max(y + dy, 0), h - 1), xx = min(max(x + dx, 0), w - 1); m = fminf(m, a[yy * w + xx]); } b[y * w + x] = m; }
K(dilate_u8)(const unsigned char *a, int *b, int w, int h, int r) { int x = GX, y = GY; if (x + 2 * r >= w || y + 2 * r >= h) return; int m = 0; for (int dy = 0; dy <= 2 * r; dy++) for (int dx = 0; dx <= 2 * r; dx++) m = max(m, (int)a[(y + dy) * w + x + dx]); b[y * w + x] = m; }
K(box_clamp)(const float *a, float *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; float s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = min(max(y + dy, 0), h - 1), xx = min(max(x + dx, 0), w - 1); s += a[yy * w + xx]; } b[y * w + x] = s / ((2 * r + 1) * (2 * r + 1)); }
K(box_zero)(const int *a, int *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; int s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = y + dy, xx = x + dx; if (yy >= 0 && yy < h && xx >= 0 && xx < w) s += a[yy * w + xx]; } b[y * w + x] = s; }
K(gauss_clamp)(const float *a, const float *g, float *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; float s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = min(max(y + dy, 0), h - 1), xx = min(max(x + dx, 0), w - 1); s += g[dy + r] * g[dx + r] * a[yy * w + xx]; } b[y * w + x] = s; }
K(conv_wrap)(const float *a, const float *k, float *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; float s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = (y + dy + h) % h, xx = (x + dx + w) % w; s += k[(dy + r) * (2 * r + 1) + dx + r] * a[yy * w + xx]; } b[y * w + x] = s; }
K(conv_zero)(const float *a, const float *k, float *b, int w, int h, int r) { int x = GX, y = GY; if (x >= w || y >= h) return; float s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) { int yy = y + dy, xx = x + dx; if (yy >= 0 && yy < h && xx >= 0 && xx < w) s += k[(dy + r) * (2 * r + 1) + dx + r] * a[yy * w + xx]; } b[y * w + x] = s; }
K(conv_int)(const int *a, const int *k, int *b, int w, int h, int r) { int x = GX, y = GY; if (x < r || y < r || x >= w - r || y >= h - r) return; int s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) s += k[(dy + r) * (2 * r + 1) + dx + r] * a[(y + dy) * w + x + dx]; b[y * w + x] = s; }
K(fir_causal)(const float *x, const float *h, float *y, int n, int taps) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < taps; k++) if (i - k >= 0) s += h[k] * x[i - k]; y[i] = s; }
K(fir_valid)(const float *x, const float *h, float *y, int n, int taps) { int i = GX; if (i + taps > n) return; float s = 0; for (int k = 0; k < taps; k++) s += h[k] * x[i + k]; y[i] = s; }
K(local_contrast)(const float *a, float *b, int w, int h, int r) { int x = GX, y = GY; if (x < r || y < r || x >= w - r || y >= h - r) return; float s = 0; for (int dy = -r; dy <= r; dy++) for (int dx = -r; dx <= r; dx++) s += a[(y + dy) * w + x + dx]; b[y * w + x] = a[y * w + x] - s / ((2 * r + 1) * (2 * r + 1)); }
// ---------------------------------------------------------------- every thread replays a common prefix
K(ema)(const float *x, float *y, int n, float a) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s = s * (1 - a) + x[k] * a; y[i] = s; }
K(running_dot)(const float *x, const float *w, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k] * w[k]; y[i] = s; }
K(drain)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 100; for (int k = 0; k < i; k++) s -= x[k] * x[k]; y[i] = s; }
K(biquad)(const float *x, float *y, int n, float b0, float b1, float a1, float a2) { int i = GX; if (i >= n) return; float y1 = 0, y2 = 0, x1 = 0, out = 0; for (int k = 0; k <= i; k++) { out = b0 * x[k] + b1 * x1 - a1 * y1 - a2 * y2; y2 = y1; y1 = out; x1 = x[k]; } y[i] = out; }
K(cummax)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = -INFINITY; for (int k = 0; k <= i; k++) s = fmaxf(s, x[k]); y[i] = s; }
K(cummax_gt)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = -1e30f; for (int k = 0; k <= i; k++) if (x[k] > s) s = x[k]; y[i] = s; }
K(horner_hash)(const int *x, int *y, int n) { int i = GX; if (i >= n) return; unsigned h = 5381; for (int k = 0; k <= i; k++) h = h * 33 + (unsigned)x[k]; y[i] = (int)h; }
K(lcg_jump)(unsigned *y, int n, unsigned seed) { int i = GX; if (i >= n) return; unsigned s = seed; for (int k = 0; k < i; k++) s = s * 1664525u + 1013904223u; y[i] = s; }
K(xorshift)(unsigned *y, int n) { int i = GX; if (i >= n) return; unsigned s = 2463534242u; for (int k = 0; k < i; k++) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; } y[i] = s; }
K(suffix_i32)(const int *x, int *y, int n) { int i = GX; if (i >= n) return; int s = 0; for (int k = i; k < n; k++) s += x[k]; y[i] = s; }
K(suffix_max)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = -INFINITY; for (int k = i; k < n; k++) s = fmaxf(s, x[k]); y[i] = s; }
K(leaky_rows)(const float *x, float *y, int n, int rows) { int i = GX, r = GY; if (i >= n || r >= rows) return; float s = 0; for (int k = 0; k <= i; k++) { s = 0.9f * s + x[r * n + k]; if (s < 0) s = 0; } y[r * n + i] = s; }
K(prefix_mean)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k]; y[i] = s / (i + 1); }
// ---------------------------------------------------------------- scattered updates
K(hist_u16)(const unsigned short *d, unsigned *h, int n) { int i = GX; if (i < n) atomicAdd(&h[d[i]], 1u); }
K(hist_shift)(const unsigned *d, unsigned *h, int n) { int i = GX; if (i < n) atomicAdd(&h[(d[i] >> 20) & 255], 1u); }
K(hist_two)(const unsigned char *d, unsigned *h, unsigned *g, int n) { int i = GX; if (i < n) { atomicAdd(&h[d[i]], 1u); atomicAdd(&g[d[i] >> 4], 1u); } }
K(hist_2d)(const unsigned char *d, unsigned *h, int w, int ht) { int x = GX, y = GY; if (x < w && y < ht) atomicAdd(&h[d[y * w + x] >> 2], 1u); }
K(hist_weighted)(const unsigned char *d, unsigned *h, int n) { int i = GX; if (i < n) atomicAdd(&h[d[i] >> 3], (unsigned)d[i]); }
K(joint_hist)(const unsigned char *a, const unsigned char *b, unsigned *h, int n) { int i = GX; if (i < n) atomicAdd(&h[(a[i] >> 4) * 16 + (b[i] >> 4)], 1u); }
K(bucket_max)(const unsigned *d, int *h, int n) { int i = GX; if (i < n) atomicMax(&h[d[i] & 63], (int)(d[i] >> 6)); }
K(count_if)(const int *d, unsigned *c, int n, int lim) { int i = GX; if (i < n && d[i] < lim) atomicAdd(c, 1u); }
K(sum_2d)(const int *d, int *c, int w, int h) { int x = GX, y = GY; if (x < w && y < h) atomicAdd(c, d[y * w + x]); }
// ---------------------------------------------------------------- charges of both signs
K(coulomb)(const float4 *p, float4 *a, int n) { int i = GX; if (i >= n) return; float x = 0, y = 0, z = 0; for (int j = 0; j < n; j++) { float dx = p[j].x - p[i].x, dy = p[j].y - p[i].y, dz = p[j].z - p[i].z; float d2 = dx * dx + dy * dy + dz * dz + 1e-3f, r = 1.0f / sqrtf(d2), f = p[j].w * r * r * r; x += dx * f; y += dy * f; z += dz * f; } a[i] = make_float4(x, y, z, 0); }
