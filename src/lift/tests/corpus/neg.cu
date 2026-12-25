// Near misses. None of these may be replaced by the algorithm it resembles (or, if something is recognised, the result must be identical).
#include <cuda_runtime.h>
#define K(n) extern "C" __global__ void n
#define GX (blockIdx.x * blockDim.x + threadIdx.x)
#define GY (blockIdx.y * blockDim.y + threadIdx.y)
#define PI 3.14159265358979f
#define MMHEAD int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0;
K(n_minplus)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 1e30f; for (int k = 0; k < n; k++) s = fminf(s, A[i * n + k] + B[k * n + j]); C[i * n + j] = s; }
K(n_mm_sum)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] + B[k * n + j]; C[i * n + j] = s; }
K(n_mm_abs)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += fabsf(A[i * n + k] * B[k * n + j]); C[i * n + j] = s; }
K(n_mm_diag)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) if (k != i) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_mm_tri)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k <= i; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_mm_horner)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s = s * 0.5f + A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_mm_altsign)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s = A[i * n + k] * B[k * n + j] - s; C[i * n + j] = s; }
K(n_mm_break)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) { float a = A[i * n + k]; if (a == 0) break; s += a * B[k * n + j]; } C[i * n + j] = s; }
K(n_mm_skipzero)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) { float a = A[i * n + k]; if (a > 0.1f) s += a * B[k * n + j]; } C[i * n + j] = s; }
K(n_mm_racy)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j / 2] = s; }
K(n_mm_modk)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[((k * 3) % n) * n + j]; C[i * n + j] = s; }
K(n_mm_gather)(const float *A, const float *B, float *C, const int *p, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[p[k] * n + j]; C[i * n + j] = s; }
K(n_mm_three)(const float *A, const float *B, float *C, const float *w, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j] * w[k]; C[i * n + j] = s; }
K(n_mm_volatile)(const float *A, volatile const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_mm_selfread)(const float *A, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * C[k * n + j]; C[i * n + j] = s; }
K(n_mm_noguard)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_mm_extrawrite)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; if (i == j) C[0] = 1.0f; }
K(n_mm_trailing)(const float *A, const float *B, float *C, int n) { MMHEAD for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; if (s > 0.5f) s = 0; C[i * n + j] = s; }
K(n_mm_doubleacc)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; double s = 0; for (int k = 0; k < n; k++) s += (double)A[i * n + k] * B[k * n + j]; C[i * n + j] = (float)s; }
K(n_mm_tiled_nobar)(const float *A, const float *B, float *C, int N) { __shared__ float As[16][16], Bs[16][16]; int tx = threadIdx.x, ty = threadIdx.y, row = blockIdx.y * 16 + ty, col = blockIdx.x * 16 + tx; float s = 0; for (int m = 0; m < N / 16; ++m) { As[ty][tx] = A[row * N + m * 16 + tx]; Bs[ty][tx] = B[(m * 16 + ty) * N + col]; for (int k = 0; k < 16; ++k) s += As[ty][k] * Bs[k][tx]; __syncthreads(); } C[row * N + col] = s; }
K(n_mm_tiled_overlap)(const float *A, const float *B, float *C, int N) { __shared__ float As[256]; int tx = threadIdx.x, ty = threadIdx.y, row = blockIdx.y * 16 + ty, col = blockIdx.x * 16 + tx; float s = 0; for (int m = 0; m < N / 16; ++m) { As[ty * 8 + tx] = A[row * N + m * 16 + tx]; __syncthreads(); for (int k = 0; k < 16; ++k) s += As[ty * 8 + k] * B[(m * 16 + k) * N + col]; __syncthreads(); } C[row * N + col] = s; }
K(n_imm_shift)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += (A[i * n + k] * B[k * n + j]) >> 4; C[i * n + j] = s; }
K(n_imm_sat)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) { s += A[i * n + k] * B[k * n + j]; if (s > 1000000) s = 1000000; } C[i * n + j] = s; }
K(n_scan_reset)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) { if (x[k] > 0.9f) s = 0; s += x[k]; } y[i] = s; }
K(n_scan_usesi)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k] * x[i]; y[i] = s; }
K(n_scan_inplace)(float *x, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k]; x[i] = s; }
K(n_scan_step2)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k += 2) s += x[k]; y[i] = s; }
K(n_suffix)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = i; k < n; k++) s += x[k]; y[i] = s; }
K(n_hist_nonatomic)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) b[d[i]]++; }
K(n_hist_pos)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i] + (i & 3) * 256], 1u); }
K(n_hist_two)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i + 1 < n) atomicAdd(&b[(d[i] ^ d[i + 1])], 1u); }
K(n_hist_unbounded)(const int *d, int *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i]], 1); }
K(n_hist_ret)(const unsigned char *d, unsigned *b, unsigned *o, int n) { int i = GX; if (i < n) o[i] = atomicAdd(&b[d[i]], 1u); }
K(n_dft_nohalf)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -PI * (float)((long)i * k % n) / n; re += x[k].x * cosf(a) - x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } X[i].x = re; X[i].y = im; }
K(n_dft_sign)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2 * PI * (float)((long)i * k % n) / n; re += x[k].x * cosf(a) + x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } X[i].x = re; X[i].y = im; }
K(n_dct)(const float *x, float *X, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < n; k++) s += x[k] * cosf(PI / n * (k + 0.5f) * i); X[i] = s; }
K(n_dft_window)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 1; k < n; k++) { float a = -2 * PI * (float)((long)i * k % n) / n; re += x[k].x * cosf(a) - x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } X[i].x = re; X[i].y = im; }
K(n_dft_modm)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2 * PI * (float)((long)i * k % (n + 1)) / n; re += x[k].x * cosf(a) - x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } X[i].x = re; X[i].y = im; }
K(n_box_clamp)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y >= h || x >= w) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) { int yy = min(max(y + dy, 0), h - 1), xx = min(max(x + dx, 0), w - 1); s += a[yy * w + xx]; } b[y * w + x] = s; }
K(n_box_median)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) s = fmaxf(s, a[(y + dy) * w + x + dx]); b[y * w + x] = s; }
K(n_box_disc)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) if (dx * dx + dy * dy <= R * R) s += a[(y + dy) * w + x + dx]; b[y * w + x] = s; }
K(n_box_dilated)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y < 2 * R || x < 2 * R || y >= h - 2 * R || x >= w - 2 * R) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) s += a[(y + 2 * dy) * w + x + 2 * dx]; b[y * w + x] = s; }
K(n_bilateral)(const float *a, const float *g, float *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; float s = 0, c = a[y * w + x]; for (int dy = 0; dy <= 2 * R; dy++) for (int dx = 0; dx <= 2 * R; dx++) { float v = a[(y + dy - R) * w + x + dx - R]; s += g[dy * (2 * R + 1) + dx] * v * c; } b[y * w + x] = s; }
K(n_nbody_r2)(const float4 *p, float4 *acc, int n, float eps2) { int i = GX; if (i >= n) return; float4 q = p[i]; float ax = 0, ay = 0, az = 0; for (int j = 0; j < n; j++) { float4 r = p[j]; float dx = r.x - q.x, dy = r.y - q.y, dz = r.z - q.z; float d2 = dx * dx + dy * dy + dz * dz + eps2; float inv = 1.0f / sqrtf(d2); float s = r.w * inv * inv; ax += dx * s; ay += dy * s; az += dz * s; } acc[i] = make_float4(ax, ay, az, 0); }
K(n_nbody_aniso)(const float4 *p, float4 *acc, int n, float eps2) { int i = GX; if (i >= n) return; float4 q = p[i]; float ax = 0, ay = 0, az = 0; for (int j = 0; j < n; j++) { float4 r = p[j]; float dx = r.x - q.x, dy = r.y - q.y, dz = r.z - q.z; float d2 = dx * dx + dy * dy + 2 * dz * dz + eps2; float inv = 1.0f / sqrtf(d2); float s = r.w * inv * inv * inv; ax += dx * s; ay += dy * s; az += dz * s; } acc[i] = make_float4(ax, ay, az, 0); }
K(n_transpose_cond)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < h && x < w && x != y) b[x * h + y] = a[y * w + x]; }
K(n_transpose_scale)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < h && x < w) b[x * h + y] = 2 * a[y * w + x]; }
K(n_transpose_inplace)(float *a, int n) { int y = GY, x = GX; if (y < n && x < y) { float t = a[y * n + x]; a[y * n + x] = a[x * n + y]; a[x * n + y] = t; } }
K(n_sum_nonatomic)(const float *x, float *r, int n) { int i = GX; if (i < n) *r += x[i]; }
K(n_sum_i32_cond)(const int *x, int *r, int n) { int i = GX; if (i < n && x[i] > 0) atomicAdd(r, x[i]); }
K(n_mm_overflow)(const float *A, const float *B, float *C, int n, int big) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[(i * big * 65536 + k) & 1023] * B[k * n + j]; C[i * n + j] = s; }
K(n_dft_outperm)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2 * PI * (float)((long)i * k % n) / n; re += x[k].x * cosf(a) - x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } int o = 31 * i % n; X[o].x = re; X[o].y = im; }
K(n_mm_outperm)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + 31 * j % n] = s; }
K(n_mm_tiled_bytes)(const float *A, const float *B, float *C, int N) { __shared__ char As[2048]; int tx = threadIdx.x, ty = threadIdx.y, row = blockIdx.y * 16 + ty, col = blockIdx.x * 16 + tx; float s = 0; for (int m = 0; m < N / 16; ++m) { *(float *)(As + ty * 64 + tx) = A[row * N + m * 16 + tx]; __syncthreads(); for (int k = 0; k < 16; ++k) s += *(float *)(As + ty * 64 + k) * B[(m * 16 + k) * N + col]; __syncthreads(); } C[row * N + col] = s; }
K(n_scan_outperm)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k]; y[31 * i % n] = s; }
K(n_mm_repeat)(const float *A, const float *B, float *C, int n, int r) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int q = 0; q < r; q++) for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_gemv_repeat)(const float *A, const float *x, float *y, int n, int r) { int i = GX; if (i >= n) return; float s = 0; for (int q = 0; q < r; q++) for (int k = 0; k < n; k++) s += A[i * n + k] * x[k]; y[i] = s; }
K(n_imm_repeat)(const int *A, const int *B, int *C, int n, int r) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int q = 0; q < r; q++) for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(n_dft_repeat)(const float2 *x, float2 *X, int n, int r) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int q = 0; q < r; q++) for (int k = 0; k < n; k++) { float a = -2 * PI * (float)((long)i * k % n) / n; re += x[k].x * cosf(a) - x[k].y * sinf(a); im += x[k].x * sinf(a) + x[k].y * cosf(a); } X[i].x = re; X[i].y = im; }
K(n_box_repeat)(const int *x, int *y, int n, int r) { int i = GX; if (i < 4 || i >= n - 4) return; int s = 0; for (int q = 0; q < r; q++) for (int k = -4; k <= 4; k++) s += x[i + k]; y[i] = s; }

