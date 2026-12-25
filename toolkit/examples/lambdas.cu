// A parallel for loop that takes device lambdas, kernels over several types, and a class with virtual functions on the device.
#include <cuda_runtime.h>

#include <vector>

#include "check.h"

template <class F>
__global__ void run(F f, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i < n) f(i);
}
template <class F>
void parallel_for(int n, F f) {
  run<<<(n + 255) / 256, 256>>>(f, n);
}

template <class T, int Power>
struct Monomial {
  T factor;
  __device__ T operator()(T x) const {
    T r = factor;
    for (int k = 0; k < Power; k++) r *= x;
    return r;
  }
};

template <class T, class Function>
void check_type(const char* name, Function f, T (*reference)(int)) {
  const int n = 5000;
  T* d;
  CUDA(cudaMalloc(&d, n * sizeof(T)));
  parallel_for(n, [=] __device__(int i) { d[i] = f(T(i % 9)); });
  std::vector<T> got(n), expected(n);
  CUDA(cudaMemcpy(got.data(), d, n * sizeof(T), cudaMemcpyDeviceToHost));
  for (int i = 0; i < n; i++) expected[i] = reference(i % 9);
  check_equal(name, got, expected);
  CUDA(cudaFree(d));
}

struct Shape {
  __device__ virtual int area() const = 0;
};
struct Square : Shape {
  int a;
  __device__ explicit Square(int a) : a(a) {}
  __device__ int area() const override { return a * a; }
};
struct Rectangle : Shape {
  int a, b;
  __device__ Rectangle(int a, int b) : a(a), b(b) {}
  __device__ int area() const override { return a * b; }
};

__global__ void areas(int* out) {
  const int i = threadIdx.x;
  const Square square(i);
  const Rectangle rectangle(i, 3);
  const Shape* const shape = i % 2 ? static_cast<const Shape*>(&square) : &rectangle;
  out[i] = shape->area();
}

int main() {
  check_type<int>("int, cube", Monomial<int, 3>{2}, [](int x) { return 2 * x * x * x; });
  check_type<double>("double, square", Monomial<double, 2>{0.5}, [](int x) { return 0.5 * x * x; });
  check_type<unsigned char>("unsigned char, line", Monomial<unsigned char, 1>{31}, [](int x) { return (unsigned char)(31 * x); });

  int* d;
  CUDA(cudaMalloc(&d, 64 * sizeof(int)));
  areas<<<1, 64>>>(d);
  std::vector<int> got(64), expected(64);
  CUDA(cudaMemcpy(got.data(), d, 64 * sizeof(int), cudaMemcpyDeviceToHost));
  for (int i = 0; i < 64; i++) expected[i] = i % 2 ? i * i : i * 3;
  check_equal("virtual functions", got, expected);
  CUDA(cudaFree(d));
  return finish();
}
