// First tutorial programs: vector addition, saxpy, dot product by a tree of reductions, pitched 2-D copies, transpose, matrix times vector, triad.
#include "program.h"

__global__ void vector_add(const float* a, const float* b, float* c, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) c[i] = a[i] + b[i];
}
__global__ void saxpy(float a, const float* x, float* y, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = a * x[i] + y[i];
}
// One thread per block, as in "CUDA by example".
__global__ void add_one_thread(const int* a, const int* b, int* c) { c[blockIdx.x] = a[blockIdx.x] + b[blockIdx.x]; }

// Each block sums its elements in shared memory by halving.
__global__ void reduce_blocks(const long long* in, long long* out, int n) {
  __shared__ long long s[64];
  const int t = threadIdx.x, i = blockIdx.x * blockDim.x + t;
  s[t] = i < n ? in[i] : 0;
  __syncthreads();
  for (int half = blockDim.x / 2; half > 0; half >>= 1) {
    if (t < half) s[t] += s[t + half];
    __syncthreads();
  }
  if (t == 0) out[blockIdx.x] = s[0];
}
__global__ void products(const int* a, const int* b, long long* c, int n) {
  int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) c[i] = (long long)a[i] * b[i];
}

__global__ void transpose(const int* in, int* out, int rows, int cols) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x < cols && y < rows) out[x * rows + y] = in[y * cols + x];
}
// The version with a tile in shared memory.
__global__ void transpose_tiles(const int* in, int* out, int rows, int cols) {
  __shared__ int tile[16][16];
  const int x = blockIdx.x * 16 + threadIdx.x, y = blockIdx.y * 16 + threadIdx.y;
  if (x < cols && y < rows) tile[threadIdx.y][threadIdx.x] = in[y * cols + x];
  __syncthreads();
  const int r = blockIdx.y * 16 + threadIdx.x, c = blockIdx.x * 16 + threadIdx.y;
  if (r < rows && c < cols) out[c * rows + r] = tile[threadIdx.x][threadIdx.y];
}
__global__ void pitched_scale(float* p, size_t pitch, int w, int h, float f) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= w || y >= h) return;
  float* row = (float*)((char*)p + y * pitch);
  row[x] = row[x] * f + float(x - y);
}
__global__ void matrix_vector(const double* a, const double* x, double* y, int rows, int cols) {
  const int r = blockIdx.x * blockDim.x + threadIdx.x;
  if (r >= rows) return;
  double sum = 0;
  for (int c = 0; c < cols; c++) sum += a[r * cols + c] * x[c];
  y[r] = sum;
}
__global__ void triad(double* a, const double* b, const double* c, double s, int n) {
  for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) a[i] = b[i] + s * c[i];
}

int main() {
  for (int n : {1, 2, 3, 31, 33, 127, 1000, 4097, 100003}) {
    Random r(n);
    Buffer<float> x(make<float>(n, [&](size_t) { return r.uniform() * 100 - 50; })), y(make<float>(n, [&](size_t) { return r.uniform(); })), z(n);
    for (int block : {1, 7, 64, 256}) {
      if (block == 1 && n > 5000) continue;
      LAUNCH(vector_add, blocks_for(n, block), block, x, y, z, n);
      save(at("vector_add", n, block), z.get(), 1e-5);  // x + y cancels
      LAUNCH(saxpy, blocks_for(n, block), block, 1.7f, x, y, n);
      save(at("saxpy", n, block), y.get(), 1e-6);
    }
    for (int i = 0; i < 40; i++) LAUNCH(saxpy, blocks_for(n, 128), 128, i % 2 ? -0.5f : 0.25f, x, y, n);
    save(at("saxpy40", n), y.get(), 1e-4);
    Buffer<int> a(make<int>(n, [&](size_t) { return int(r.next()); })), b(make<int>(n, [&](size_t) { return int(r.next()) >> 8; })), c(n);
    if (n < 5000) {
      LAUNCH(add_one_thread, n, 1, (const int*)b, (const int*)b, c);
      save(at("add_one_thread", n), c.get());
    }
    Buffer<long long> p(n), sums(blocks_for(n, 64)), total(1);
    LAUNCH(products, blocks_for(n, 256), 256, a, b, p, n);
    int left = n;
    const long long* from = p;
    std::vector<std::unique_ptr<Buffer<long long>>> levels;
    while (left > 1 || from == p) {
      const int blocks = blocks_for(left, 64);
      levels.push_back(std::make_unique<Buffer<long long>>(blocks));
      LAUNCH(reduce_blocks, blocks, 64, from, *levels.back(), left);
      from = *levels.back(), left = blocks;
    }
    save(at("dot", n), levels.back()->get());
    Buffer<double> d(n), e(make<double>(n, [&](size_t) { return r.uniform(); })), f(make<double>(n, [&](size_t) { return r.uniform(); }));
    for (int i = 0; i < 3; i++) LAUNCH(triad, 3, 50, d, e, f, 3.25 + i, n);
    save(at("triad", n), d.get(), 1e-15);
  }
  const int shapes[][2] = {{1, 1}, {1, 17}, {17, 1}, {5, 3}, {16, 16}, {33, 47}, {100, 257}, {300, 200}};
  for (auto [rows, cols] : shapes) {
    Random r(rows * 1000 + cols);
    Buffer<int> in(make<int>(rows * cols, [&](size_t) { return int(r.next()); })), out(rows * cols), out2(rows * cols);
    for (int i = 0; i < 2; i++) {
      LAUNCH(transpose, dim3(blocks_for(cols, 8), blocks_for(rows, 4)), dim3(8, 4), in, out, rows, cols);
      LAUNCH(transpose_tiles, dim3(blocks_for(cols, 16), blocks_for(rows, 16)), dim3(16, 16), in, out2, rows, cols);
    }
    save(at("transpose", rows, cols), out.get());
    save(at("transpose_tiles", rows, cols), out2.get());
    float* p;
    size_t pitch;
    CUDA(cudaMallocPitch(&p, &pitch, cols * sizeof(float), rows));
    std::vector<float> h = make<float>(rows * cols, [&](size_t) { return r.uniform(); });
    CUDA(cudaMemcpy2D(p, pitch, h.data(), cols * sizeof(float), cols * sizeof(float), rows, cudaMemcpyHostToDevice));
    for (int i = 0; i < 5; i++) LAUNCH(pitched_scale, dim3(blocks_for(cols, 32), blocks_for(rows, 2)), dim3(32, 2), p, pitch, cols, rows, 0.75f);
    CUDA(cudaMemcpy2D(h.data(), cols * sizeof(float), p, pitch, cols * sizeof(float), rows, cudaMemcpyDeviceToHost));
    CUDA(cudaFree(p));
    save(at("pitched", rows, cols), h, 1e-5);
    Buffer<double> m(make<double>(rows * cols, [&](size_t) { return r.uniform() - 0.5; })), v(make<double>(cols, [&](size_t) { return r.uniform(); })), w(rows);
    for (int i = 0; i < 2; i++) LAUNCH(matrix_vector, blocks_for(rows, 32), 32, m, v, w, rows, cols);
    save(at("matrix_vector", rows, cols), w.get(), 1e-13);
  }
  return finish();
}
