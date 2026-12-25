// The runtime around the kernels: streams that wait for each other's events, pinned and managed memory, symbols, 2-D and 3-D copies, memsets of every
// width, copies inside device memory, many allocations, and kernels whose size changes from launch to launch.
#include "program.h"
#ifndef __CUDACC__
// Here every call takes effect at once, which is one of the orders that the program allows.
#define __managed__
using cudaStream_t = int;
using cudaEvent_t = int;
inline int cudaStreamCreate(int*) { return 0; }
inline int cudaStreamDestroy(int) { return 0; }
inline int cudaStreamSynchronize(int) { return 0; }
inline int cudaEventCreate(int*, unsigned = 0) { return 0; }
inline int cudaEventDestroy(int) { return 0; }
inline int cudaEventRecord(int, int) { return 0; }
inline int cudaEventSynchronize(int) { return 0; }
inline int cudaStreamWaitEvent(int, int, unsigned) { return 0; }
inline int cudaMemcpyAsync(void* d, const void* s, size_t n, int kind, int) { return cudaMemcpy(d, s, n, kind); }
inline int cudaMemsetAsync(void* d, int v, size_t n, int) { return cudaMemset(d, v, n); }
template <class T> int cudaMallocHost(T** p, size_t n) { return cudaMalloc(p, n); }
template <class T> int cudaMallocManaged(T** p, size_t n) { return cudaMalloc(p, n); }
inline int cudaFreeHost(void* p) { return cudaFree(p); }
template <class T> int cudaMemcpyToSymbol(T& symbol, const void* s, size_t n) { std::memcpy(&symbol, s, n); return 0; }
template <class T> int cudaMemcpyFromSymbol(void* d, const T& symbol, size_t n) { std::memcpy(d, &symbol, n); return 0; }
inline int cudaMemset2D(void* p, size_t pitch, int v, size_t w, size_t h) {
  for (size_t i = 0; i < h; i++) std::memset(static_cast<char*>(p) + i * pitch, v, w);
  return 0;
}
#define LAUNCH_STREAM(stream, kernel, grid, block, ...) LAUNCH(kernel, grid, block, __VA_ARGS__)
#define VARIABLE static
constexpr unsigned cudaEventDisableTiming = 2;
#else
#define LAUNCH_STREAM(stream, kernel, grid, block, ...) kernel<<<grid, block, 0, stream>>>(__VA_ARGS__)
#define VARIABLE __device__
#endif

__constant__ float coefficients[4];
VARIABLE int counters[8];

__global__ void polynomial(const float* x, float* y, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) y[i] = ((coefficients[3] * x[i] + coefficients[2]) * x[i] + coefficients[1]) * x[i] + coefficients[0];
}
__global__ void count(const int* v, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) atomicAdd(&counters[v[i] & 7], v[i] >> 3);
}
__global__ void step(const int* a, int* b, int n, int salt) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) b[i] = int(unsigned(a[i]) * 31u) + (a[(i + 1) % n] ^ salt);
}
__global__ void combine(const int* a, const int* b, int* c, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) c[i] = a[i] - b[n - 1 - i];
}
__global__ void triangle(int* sums, const int* v, int row) {  // a launch per row, each larger than the last
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i <= row) atomicAdd(&sums[row], v[i] * (row - i + 1));
}

int main() {
  for (int n : {1, 3, 100, 4097, 70000}) {
    Random r(n);
    const int blocks = blocks_for(n, 128);
    const std::vector<float> start = make<float>(n, [&](size_t) { return r.uniform() * 2 - 1; });
    Buffer<float> x(start), y(n);
    for (int k = 0; k < 5; k++) {  // the kernel is still pending when the constants change
      const float c[4] = {float(k), 1.5f, -0.25f * k, 0.125f};
      CUDA(cudaMemcpyToSymbol(coefficients, c, sizeof c));
      LAUNCH(polynomial, blocks, 128, x, y, n);
      LAUNCH(polynomial, blocks, 128, y, x, n);
    }
    save(at("polynomial", n), x.get(), 1e-2);  // ten polynomials deep
    const std::vector<int> numbers = make<int>(n, [&](size_t) { return r.below(100000); });
    Buffer<int> v(numbers);
    const int zeros[8] = {};
    CUDA(cudaMemcpyToSymbol(counters, zeros, sizeof zeros));
    for (int k = 0; k < 3; k++) LAUNCH(count, blocks, 128, v, n);
    std::vector<int> counted(8);
    CUDA(cudaMemcpyFromSymbol(counted.data(), counters, sizeof zeros));
    save(at("counters", n), counted);

    // Two streams compute from the same input, a third one waits for both.
    cudaStream_t s[3] = {};
    cudaEvent_t done[2] = {};
    for (cudaStream_t& t : s) CUDA(cudaStreamCreate(&t));
    CUDA(cudaEventCreate(&done[0]));
    CUDA(cudaEventCreate(&done[1], cudaEventDisableTiming));
    int *pinned, *result;
    CUDA(cudaMallocHost(&pinned, n * sizeof(int)));
    CUDA(cudaMallocHost(&result, n * sizeof(int)));
    Buffer<int> a(n), b(n), c(n), d(n), e(n);
    std::vector<int> all;
    for (int round = 0; round < 6; round++) {
      for (int i = 0; i < n; i++) pinned[i] = numbers[i] + round;
      CUDA(cudaMemcpyAsync(a, pinned, n * sizeof(int), cudaMemcpyHostToDevice, s[0]));
      CUDA(cudaEventRecord(done[0], s[0]));
      CUDA(cudaStreamWaitEvent(s[1], done[0], 0));
      LAUNCH_STREAM(s[0], step, blocks, 128, a, b, n, round);
      LAUNCH_STREAM(s[1], step, blocks, 128, a, c, n, round + 100);
      LAUNCH_STREAM(s[1], step, blocks, 128, c, d, n, round + 200);
      CUDA(cudaEventRecord(done[0], s[0]));
      CUDA(cudaEventRecord(done[1], s[1]));
      CUDA(cudaStreamWaitEvent(s[2], done[0], 0));
      CUDA(cudaStreamWaitEvent(s[2], done[1], 0));
      LAUNCH_STREAM(s[2], combine, blocks, 128, b, d, e, n);
      CUDA(cudaMemcpyAsync(result, e, n * sizeof(int), cudaMemcpyDeviceToHost, s[2]));
      CUDA(cudaStreamSynchronize(s[2]));
      all.insert(all.end(), result, result + std::min(n, 5000));
    }
    save(at("streams", n), all);
    for (cudaStream_t t : s) CUDA(cudaStreamDestroy(t));
    for (cudaEvent_t t : done) CUDA(cudaEventDestroy(t));
    CUDA(cudaFreeHost(pinned));
    CUDA(cudaFreeHost(result));

    int *m, *w;
    CUDA(cudaMallocManaged(&m, n * sizeof(int)));
    CUDA(cudaMallocManaged(&w, n * sizeof(int)));
    for (int i = 0; i < n; i++) m[i] = numbers[i];
    for (int k = 0; k < 6; k++) {
      LAUNCH(step, blocks, 128, m, w, n, k);
      CUDA(cudaDeviceSynchronize());
      for (int i = 0; i < n; i += 3) m[i] = w[i] / 2;
    }
    save(at("managed", n), std::vector<int>(m, m + n));
    CUDA(cudaFree(m));
    CUDA(cudaFree(w));

    // Copies between parts of a buffer, between launches that use them.
    Buffer<int> big(3 * n);
    big.zero();
    for (int k = 0; k < 4; k++) {
      CUDA(cudaMemcpy(big + n, v, n * sizeof(int), cudaMemcpyDeviceToDevice));
      LAUNCH(step, blocks, 128, big + n, big + 2 * n, n, k);
      CUDA(cudaMemcpy(big, big + 2 * n, n * sizeof(int), cudaMemcpyDeviceToDevice));
      LAUNCH(combine, blocks, 128, big, big + n, v, n);
      CUDA(cudaMemset(big + n / 2, k, n / 3 * sizeof(int)));
    }
    save(at("copies", n), big.get());
    save(at("copies_v", n), v.get());
    std::vector<int> sum(1);
    for (int k = 0; k < 300; k++) {  // temporary arrays, as in many simple programs
      Buffer<int> t(n % 1000 + k + 1);
      CUDA(cudaMemset(t, k, t.n * sizeof(int)));
      LAUNCH(step, blocks_for(int(t.n), 64), 64, t, t.p + 0, 1, k);
      sum[0] = int(unsigned(sum[0]) * 7u) + t.get()[0];
    }
    save(at("temporaries", n), sum);
  }
  const int rows = 200;
  Buffer<int> sums(rows), v(make<int>(rows, [](size_t i) { return int(i * i % 23); }));
  sums.zero();
  for (int k = 0; k < 3; k++)
    for (int row = 0; row < rows; row++) LAUNCH(triangle, blocks_for(row + 1, 16), 16, sums, v, row);
  save("triangle", sums.get());
  unsigned char* image;
  size_t pitch;
  CUDA(cudaMallocPitch(&image, &pitch, 77, 31));
  CUDA(cudaMemset2D(image, pitch, 9, 77, 31));
  CUDA(cudaMemset2D(image + 3 * pitch + 5, pitch, 200, 20, 10));
  std::vector<unsigned char> pixels(77 * 31);
  CUDA(cudaMemcpy2D(pixels.data(), 77, image, pitch, 77, 31, cudaMemcpyDeviceToHost));
  save("image", pixels);
  CUDA(cudaFree(image));
  return finish();
}
