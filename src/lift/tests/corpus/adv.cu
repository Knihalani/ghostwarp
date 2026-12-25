// Adversarial kernels written by the hostile reviewer of the first round: near misses and odd spellings. Each may lift or not; if it does,
// the result must match the kernel.
#include <cuda_runtime.h>
#define K(n) extern "C" __global__ void n
#define GX (int)(blockIdx.x * blockDim.x + threadIdx.x)
#define GY (int)(blockIdx.y * blockDim.y + threadIdx.y)
#define PIB 3.14159265358979f
// --- matmul family
K(a_square)(const float *A, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * A[k * n + j]; C[i * n + j] = s; }
K(a_negzero)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = -0.0f; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(a_dblacc)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; double s = 0; for (int k = 0; k < n; k++) s += (double)A[i * n + k] * B[k * n + j]; C[i * n + j] = (float)s; }
K(a_syrk_lo)(const float *A, float *C, int n) { int i = GY, j = GX; if (i >= n || j > i) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * A[j * n + k]; C[i * n + j] = s; }
K(a_trmm)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = i; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(a_mm_Ct)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[k * n + i] * B[j * n + k]; C[j * n + i] = s; }
K(a_mm_window)(const float *A, const float *B, float *C, int n, int r0, int c0, int m) { int i = GY, j = GX; if (i < r0 || j < c0 || i >= r0 + m || j >= c0 + m) return; float s = C[i * n + j]; for (int k = 3; k < n - 2; k += 3) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(a_mm_const)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 2.5f; for (int k = 0; k < n; k++) s -= B[k * n + j] * A[i * n + k]; C[i * n + j] = s; }
K(a_mm_batched)(const float *A, const float *B, float *C, int n, int nb) { int b = GX, i = GY / n, j = GY % n; if (b >= nb || i >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[b * n * n + i * n + k] * B[b * n * n + k * n + j]; C[b * n * n + i * n + j] = s; }
K(a_mm_relu)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s > 0 ? s : 0; }
K(a_mm_skip0)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) { float a = A[i * n + k]; if (a != 0) s += a * B[k * n + j]; } C[i * n + j] = s; }
K(a_mm_i8)(const signed char *A, const signed char *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(a_mm_isub)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 77; for (int k = 0; k < n; k++) s -= A[i * n + k] * B[j * n + k]; C[i * n + j] = s; }
K(a_mm_iinc)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j] + 1; C[i * n + j] = s; }
K(a_minplus)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 1 << 30; for (int k = 0; k < n; k++) { int t = A[i * n + k] + B[k * n + j]; if (t < s) s = t; } C[i * n + j] = s; }
K(a_wrap32)(const float *A, const float *B, float *C, int n, int lda) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[(unsigned)(i * lda + k)] * B[k * n + j]; C[i * n + j] = s; }
K(a_gemv_abs)(const float *A, const float *x, float *y, int m, int n) { int i = GX; if (i >= m) return; float s = 0; for (int j = 0; j < n; j++) s += fabsf(A[i * n + j]) * x[j]; y[i] = s; }
K(a_gemv_yx)(const float *A, float *x, int m, int n) { int i = GX; if (i >= m) return; float s = 0; for (int j = 0; j < n; j++) s += A[i * n + j] * x[j]; x[n + i] = s; }
// --- scans
K(a_scan_suffix)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = i; k < n; k++) s += x[k]; y[i] = s; }
K(a_scan_w)(const float *x, const float *w, float *y, int n) { int i = GX; if (i >= n) return; float s = 1.0f; for (int k = 0; k <= i; k++) s += x[k] * w[k]; y[i] = s; }
K(a_scan_decay)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s = s * 0.75f + x[k]; y[i] = s; }
K(a_scan_back)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = i; k >= 0; k--) s += x[k]; y[i] = s; }
K(a_scan_dep)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k] - x[i]; y[i] = s; }
K(a_scan_2)(const int *x, int *y, int n) { int i = GX; if (i >= n) return; int s = 5; for (int k = 0; k <= i + 1; k++) s += x[k]; y[i] = s; }
K(a_scan_u8)(const unsigned char *x, int *y, int n) { int i = GX; if (i >= n) return; int s = 0; for (int k = 0; k < i; k++) s += x[k] * x[k]; y[i] = s; }
K(a_scan_max)(const int *x, int *y, int n) { int i = GX; if (i >= n) return; int s = -2147483647 - 1; for (int k = 0; k <= i; k++) s = x[k] > s ? x[k] : s; y[i] = s; }
// --- histograms
K(a_hist_inc)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicInc(&b[d[i]], 6u); }
K(a_hist_and)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i] & 15], 3u); }
K(a_hist_hash)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[(d[i] * 7 + 3) % 31], 1u); }
K(a_hist_s8)(const signed char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i] + 128], 1u); }
K(a_hist_s8g)(const signed char *d, unsigned *b, int n) { int i = GX; if (i < n && d[i] >= 0) atomicAdd(&b[d[i]], 1u); }
K(a_hist_sub)(const unsigned char *d, int *b, int n) { int i = GX; if (i < n) atomicSub(&b[d[i]], 2); }
K(a_hist_u16)(const unsigned short *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i]], 1u); }
K(a_hist_w)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i]], (unsigned)d[i]); }
K(a_hist_pair)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n - 1) atomicAdd(&b[d[i] ^ d[i + 1]], 1u); }
K(a_hist_u32g)(const unsigned *d, unsigned *b, int n, unsigned nb) { int i = GX; if (i < n && d[i] < nb) atomicAdd(&b[d[i]], 1u); }
K(a_hist_i32le)(const int *d, int *b, int n, int nb) { int i = GX; if (i < n) { int v = d[i]; if (v > 0 && v <= nb) atomicAdd(&b[v], 1); } }
// --- reductions
K(a_min_i32)(const int *x, int *r, int n) { int i = GX; if (i < n) atomicMin(r, x[i]); }
K(a_max_u32)(const unsigned *x, unsigned *r, int n) { int i = GX; if (i < n) atomicMax(r, x[i]); }
K(a_sum_two)(const int *x, int *r, int n) { int i = GX; if (i < n) { atomicAdd(r, x[i]); atomicAdd(r + 1, x[i] * x[i]); } }
K(a_sum_same)(const int *x, int *r, int n) { int i = GX; if (i < n) atomicAdd(r + (i & 1), x[i]); }
// --- windows
K(a_box_clamp)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y >= h || x >= w) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) { int yy = y + dy < 0 ? 0 : y + dy >= h ? h - 1 : y + dy, xx = x + dx < 0 ? 0 : x + dx >= w ? w - 1 : x + dx; s += a[yy * w + xx]; } b[y * w + x] = s / ((2 * R + 1) * (2 * R + 1)); }
K(a_box_dil)(const int *a, int *b, int n, int m) { int i = GX; if (i + 2 * m > n) return; int s = 0; for (int k = 0; k < m; k++) s += a[i + 2 * k]; b[i] = s; }
K(a_box_rect)(const int *a, int *b, int h, int w, int ry, int rx) { int y = GY, x = GX; if (y + ry > h || x + rx > w) return; int s = 9; for (int dx = 0; dx < rx; dx++) for (int dy = 0; dy < ry; dy++) s += a[(y + dy) * w + x + dx]; b[y * w + x] = s; }
K(a_conv_flip)(const float *a, const float *k, float *b, int n, int m) { int i = GX; if (i + m > n) return; float s = 0; for (int j = 0; j < m; j++) s += k[m - 1 - j] * a[i + j]; b[i] = s; }
K(a_conv_sq)(const float *a, float *b, int n, int m) { int i = GX; if (i + m > n) return; float s = 0; for (int j = 0; j < m; j++) s += a[i + j] * a[i + j]; b[i] = s; }
K(a_autocorr)(const float *a, float *b, int n, int m) { int i = GX; if (i + m > n) return; float s = 0; for (int j = 0; j < m; j++) s += a[j] * a[i + j]; b[i] = s; }
K(a_lap5)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < 1 || x < 1 || y >= h - 1 || x >= w - 1) return; int c = y * w + x; b[c] = 0.25f * (a[c - 1] + a[c + 1] + a[c - w] + a[c + w]); }
K(a_sobel)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < 1 || x < 1 || y >= h - 1 || x >= w - 1) return; int c = y * w + x; b[c] = a[c - w + 1] + 2 * a[c + 1] + a[c + w + 1] - a[c - w - 1] - 2 * a[c - 1] - a[c + w - 1]; }
// --- DFT family
K(a_dft_pi5)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = 2 * 3.14159f * i * k / n; float c = cosf(a), s = sinf(a); re += x[k].x * c + x[k].y * s; im += x[k].y * c - x[k].x * s; } X[i] = make_float2(re, im); }
K(a_dft_shift)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PIB * (float)((long)(i + 1) * k % n) / n; float c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i].x = re; X[i].y = im; }
K(a_dft_half)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -1.0f * PIB * (float)((long)i * k % n) / n; float c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i].x = re; X[i].y = im; }
K(a_dft_conj)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PIB * (float)((long)i * k % n) / n; float c = cosf(a), s = sinf(a); re += x[k].x * c + x[k].y * s; im += x[k].x * s - x[k].y * c; } X[i].x = re; X[i].y = im; }
K(a_dct2)(const float *x, float *X, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < n; k++) s += x[k] * cosf(PIB / n * (k + 0.5f) * i); X[i] = s; }
K(a_dft_long)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PIB * (float)((long)i * k % n) / n; float c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i].x = re; X[i].y = im; }
// --- n-body
K(a_nbody)(const float4 *p, float4 *acc, int n, float eps2) { int i = GX; if (i >= n) return; float4 q = p[i]; float ax = 0, ay = 0, az = 0; for (int j = 0; j < n; j++) { float4 r = p[j]; float dx = r.x - q.x, dy = r.y - q.y, dz = r.z - q.z; float d2 = dx * dx + dy * dy + dz * dz + eps2; float inv = 1.0f / sqrtf(d2); float s = r.w * inv * inv * inv; ax += dx * s; ay += dy * s; az += dz * s; } acc[i] = make_float4(ax, ay, az, 0); }
K(a_conv2d)(const float *a, const float *w, float *b, int H, int W, int R) { int y = GY, x = GX; if (y < R || x < R || y >= H - R || x >= W - R) return; float s = 0; int D = 2 * R + 1; for (int dy = 0; dy < D; dy++) for (int dx = 0; dx < D; dx++) s += w[dy * D + dx] * a[(y + dy - R) * W + x + dx - R]; b[y * W + x] = s; }
K(a_mm)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(a_imm)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
