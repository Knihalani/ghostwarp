// Kernels that should lift. K(name) = one CUDA kernel with C linkage.
#include <cuda_runtime.h>
#define K(n) extern "C" __global__ void n
#define GX (blockIdx.x * blockDim.x + threadIdx.x)
#define GY (blockIdx.y * blockDim.y + threadIdx.y)
// ---------------------------------------------------------------- GEMM in many disguises
K(mm_ijk)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(mm_rect)(const float *A, const float *B, float *C, int m, int n, int p, int lda, int ldb, int ldc) { int i = GY, j = GX; if (i < m && j < n) { float s = 0; for (int k = 0; k < p; k++) s += A[i * lda + k] * B[k * ldb + j]; C[i * ldc + j] = s; } }
K(mm_linear_id)(const float *A, const float *B, float *C, int n) { int id = GX; if (id >= n * n) return; int i = id / n, j = id % n; float s = 0; for (int k = 0; k < n; ++k) s += A[i * n + k] * B[k * n + j]; C[id] = s; }
K(mm_row_ikj)(const float *A, const float *B, float *C, int n) { int i = GX; if (i >= n) return; for (int j = 0; j < n; j++) C[i * n + j] = 0; for (int k = 0; k < n; k++) for (int j = 0; j < n; j++) C[i * n + j] += A[i * n + k] * B[k * n + j]; }
K(mm_row_ijk)(const float *A, const float *B, float *C, int n) { int i = GX; if (i >= n) return; for (int j = 0; j < n; j++) { C[i * n + j] = 0; for (int k = 0; k < n; k++) C[i * n + j] += A[i * n + k] * B[k * n + j]; } }
K(mm_col_jki)(const float *A, const float *B, float *C, int n) { int j = GX; if (j >= n) return; for (int i = 0; i < n; i++) C[i + j * n] = 0; for (int k = 0; k < n; k++) { float b = B[k + j * n]; for (int i = 0; i < n; i++) C[i + j * n] += A[i + k * n] * b; } }
K(mm_At_B)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[k * n + i] * B[k * n + j]; C[i * n + j] = s; }
K(mm_A_Bt)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[j * n + k]; C[i * n + j] = s; }
K(mm_AtBt)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[k * n + i] * B[j * n + k]; C[i * n + j] = s; }
K(mm_unroll4)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; int k = 0; for (; k + 3 < n; k += 4) { s += A[i * n + k] * B[k * n + j]; s += A[i * n + k + 1] * B[(k + 1) * n + j]; s += A[i * n + k + 2] * B[(k + 2) * n + j]; s += A[i * n + k + 3] * B[(k + 3) * n + j]; } for (; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(mm_ptrwalk)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; const float *a = A + i * n, *e = a + n, *b = B + j; float s = 0; while (a != e) { s += *a++ * *b; b += n; } C[i * n + j] = s; }
K(mm_reverse)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = n - 1; k >= 0; k--) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(mm_accum)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = C[i * n + j]; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(mm_alpha)(const float *A, const float *B, float *C, int n, float alpha, float beta) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = alpha * s + beta * C[i * n + j]; }
K(mm_sub)(const float *A, const float *B, float *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; float s = C[i * n + j]; for (int k = 0; k < n; k++) s -= A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(mm_u32idx)(const float *A, const float *B, float *C, unsigned n) { unsigned i = GY, j = GX; if (i < n && j < n) { float s = 0; for (unsigned k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; } }
K(mm_i64idx)(const float *A, const float *B, float *C, long n) { long i = GY, j = GX; if (i < n && j < n) { float s = 0; for (long k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; } }
#define T 16
K(mm_tiled)(const float *A, const float *B, float *C, int N) { __shared__ float As[T][T], Bs[T][T]; int tx = threadIdx.x, ty = threadIdx.y, row = blockIdx.y * T + ty, col = blockIdx.x * T + tx; float s = 0; for (int m = 0; m < N / T; ++m) { As[ty][tx] = A[row * N + m * T + tx]; Bs[ty][tx] = B[(m * T + ty) * N + col]; __syncthreads(); for (int k = 0; k < T; ++k) s += As[ty][k] * Bs[k][tx]; __syncthreads(); } C[row * N + col] = s; }
K(mm_f64)(const double *A, const double *B, double *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; double s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(imm_i32)(const int *A, const int *B, int *C, int n) { int i = GY, j = GX; if (i >= n || j >= n) return; int s = 0; for (int k = 0; k < n; k++) s += A[i * n + k] * B[k * n + j]; C[i * n + j] = s; }
K(imm_u32_acc)(const unsigned *A, const unsigned *B, unsigned *C, int n) { int i = GX; if (i >= n) return; for (int k = 0; k < n; k++) for (int j = 0; j < n; j++) C[i * n + j] += A[i * n + k] * B[k * n + j]; }
// ---------------------------------------------------------------- GEMV, dot, reductions
K(gemv)(const float *A, const float *x, float *y, int m, int n) { int i = GX; if (i >= m) return; float s = 0; for (int j = 0; j < n; j++) s += A[i * n + j] * x[j]; y[i] = s; }
K(gemv_t)(const float *A, const float *x, float *y, int m, int n) { int j = GX; if (j >= n) return; float s = 0; for (int i = 0; i < m; i++) s += A[i * n + j] * x[i]; y[j] = s; }
K(dot_atomic)(const float *x, const float *y, float *r, int n) { int i = GX; if (i < n) atomicAdd(r, x[i] * y[i]); }
K(sum_atomic)(const float *x, float *r, int n) { int i = GX; if (i < n) atomicAdd(r, x[i]); }
K(sum_i32)(const int *x, int *r, int n) { int i = GX; if (i < n) atomicAdd(r, x[i]); }
K(max_i32)(const int *x, int *r, int n) { int i = GX; if (i < n) atomicMax(r, x[i]); }
K(row_sum)(const int *x, int *r, int m, int n) { int i = GX; if (i >= m) return; int s = 0; for (int j = 0; j < n; j++) s += x[i * n + j]; r[i] = s; }
// ---------------------------------------------------------------- scans
K(scan_incl)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k <= i; k++) s += x[k]; y[i] = s; }
K(scan_excl)(const float *x, float *y, int n) { int i = GX; if (i >= n) return; float s = 0; for (int k = 0; k < i; k++) s += x[k]; y[i] = s; }
K(scan_i32)(const int *x, int *y, int n) { int i = GX; if (i >= n) return; int s = 0; for (int k = 0; k <= i; k++) s += x[k]; y[i] = s; }
K(scan_rows)(const float *x, float *y, int h, int w) { int r = GX; if (r >= h) return; float s = 0; for (int k = 0; k < w; k++) { s += x[r * w + k]; y[r * w + k] = s; } }
// ---------------------------------------------------------------- histogram, transpose
K(hist_u8)(const unsigned char *d, unsigned *b, int n) { int i = GX; if (i < n) atomicAdd(&b[d[i]], 1u); }
K(hist_u8_scaled)(const unsigned char *d, unsigned *b, int n, int nb) { int i = GX; if (i < n) atomicAdd(&b[d[i] * nb / 256], 1u); }
K(hist_i32)(const int *d, int *b, int n, int nb) { int i = GX; if (i < n) { int v = d[i]; if (v >= 0 && v < nb) atomicAdd(&b[v], 1); } }
K(transpose)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < h && x < w) b[x * h + y] = a[y * w + x]; }
K(transpose_u32)(const unsigned *a, unsigned *b, int h, int w) { int id = GX; if (id < h * w) { int y = id / w, x = id % w; b[x * h + y] = a[id]; } }
// ---------------------------------------------------------------- DFT
#define PI 3.14159265358979f
K(dft_mod)(const float2 *x, float2 *X, unsigned n) { unsigned i = GX; if (i >= n) return; float re = 0, im = 0; for (unsigned k = 0; k < n; k++) { float a = -2.0f * PI * (float)((i * k) % n) / (float)n; float c = cosf(a), s = sinf(a); re += x[k].x * c - x[k].y * s; im += x[k].x * s + x[k].y * c; } X[i].x = re; X[i].y = im; }
K(dft_plain)(const float2 *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = 2 * PI * i * k / n; float c = cosf(a), s = sinf(a); re += x[k].x * c + x[k].y * s; im += x[k].y * c - x[k].x * s; } X[i] = make_float2(re, im); }
K(idft_split)(const float *xr, const float *xi, float *yr, float *yi, int n) { int i = GX; if (i >= n) return; float w = 2 * PI / n, re = 0, im = 0; for (int k = 0; k < n; k++) { float a = w * (float)((long)i * k % n); re += xr[k] * cosf(a) - xi[k] * sinf(a); im += xr[k] * sinf(a) + xi[k] * cosf(a); } yr[i] = re / n; yi[i] = im / n; }
K(dft_real)(const float *x, float2 *X, int n) { int i = GX; if (i >= n) return; float re = 0, im = 0; for (int k = 0; k < n; k++) { float a = -2.0f * PI * (float)((long)i * k % n) / n; re += x[k] * cosf(a); im += x[k] * sinf(a); } X[i].x = re; X[i].y = im; }
// ---------------------------------------------------------------- windows
K(box_interior)(const float *a, float *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; float s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) s += a[(y + dy) * w + x + dx]; b[y * w + x] = s / ((2 * R + 1) * (2 * R + 1)); }
K(box_i32)(const int *a, int *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; int s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) s += a[(y + dy) * w + x + dx]; b[y * w + x] = s; }
K(box_u8)(const unsigned char *a, int *b, int h, int w, int R) { int y = GY, x = GX; if (y < R || x < R || y >= h - R || x >= w - R) return; int s = 0; for (int dy = -R; dy <= R; dy++) for (int dx = -R; dx <= R; dx++) s += a[(y + dy) * w + x + dx]; b[y * w + x] = s; }
K(movsum)(const float *a, float *b, int n, int m) { int i = GX; if (i + m > n) return; float s = 0; for (int k = 0; k < m; k++) s += a[i + k]; b[i] = s; }
K(conv2d)(const float *a, const float *w, float *b, int H, int W, int R) { int y = GY, x = GX; if (y < R || x < R || y >= H - R || x >= W - R) return; float s = 0; int D = 2 * R + 1; for (int dy = 0; dy < D; dy++) for (int dx = 0; dx < D; dx++) s += w[dy * D + dx] * a[(y + dy - R) * W + x + dx - R]; b[y * W + x] = s; }
K(blur3)(const float *a, float *b, int h, int w) { int y = GY, x = GX; if (y < 1 || x < 1 || y >= h - 1 || x >= w - 1) return; int c = y * w + x; b[c] = 0.0625f * a[c - w - 1] + 0.125f * a[c - w] + 0.0625f * a[c - w + 1] + 0.125f * a[c - 1] + 0.25f * a[c] + 0.125f * a[c + 1] + 0.0625f * a[c + w - 1] + 0.125f * a[c + w] + 0.0625f * a[c + w + 1]; }
// ---------------------------------------------------------------- n-body
K(nbody)(const float4 *p, float4 *acc, int n, float eps2) { int i = GX; if (i >= n) return; float4 q = p[i]; float ax = 0, ay = 0, az = 0; for (int j = 0; j < n; j++) { float4 r = p[j]; float dx = r.x - q.x, dy = r.y - q.y, dz = r.z - q.z; float d2 = dx * dx + dy * dy + dz * dz + eps2; float inv = 1.0f / sqrtf(d2); float s = r.w * inv * inv * inv; ax += dx * s; ay += dy * s; az += dz * s; } acc[i] = make_float4(ax, ay, az, 0); }
