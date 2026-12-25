// Shared by the programs: launches written so that both compilers accept them, and a file of results that compare.py checks against the other one.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#ifdef __CUDACC__
#include <cuda_runtime.h>
#define LAUNCH(kernel, grid, block, ...) kernel<<<grid, block>>>(__VA_ARGS__)
#define LAUNCH_SHARED(bytes, kernel, grid, block, ...) kernel<<<grid, block, bytes>>>(__VA_ARGS__)
#define DYNAMIC_SHARED(type, name) extern __shared__ type name[]
#else
#include "cuda_host.h"
#endif

#define CUDA(call)                                                                                         \
  do {                                                                                                     \
    const cudaError_t error_ = (call);                                                                     \
    if (error_ != cudaSuccess) {                                                                           \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, #call, cudaGetErrorName(error_));                 \
      std::exit(1);                                                                                        \
    }                                                                                                      \
  } while (0)

template <class T>
struct Buffer {  // device memory
  T* p = nullptr;
  size_t n;
  explicit Buffer(size_t n) : n(n) { CUDA(cudaMalloc(&p, std::max<size_t>(n, 1) * sizeof(T))); }
  explicit Buffer(const std::vector<T>& v) : Buffer(v.size()) { set(v); }
  Buffer(const Buffer&) = delete;
  ~Buffer() { cudaFree(p); }
  void set(const std::vector<T>& v) { if (n) CUDA(cudaMemcpy(p, v.data(), n * sizeof(T), cudaMemcpyHostToDevice)); }
  void zero() { if (n) CUDA(cudaMemset(p, 0, n * sizeof(T))); }
  std::vector<T> get() const {
    std::vector<T> v(n);
    if (n) CUDA(cudaMemcpy(v.data(), p, n * sizeof(T), cudaMemcpyDeviceToHost));
    return v;
  }
  operator T*() const { return p; }
};

template <class T> struct Kind;
template <> struct Kind<float> { static constexpr char letter = 'f'; };
template <> struct Kind<double> { static constexpr char letter = 'd'; };
template <> struct Kind<int> { static constexpr char letter = 'i'; };
template <> struct Kind<unsigned> { static constexpr char letter = 'I'; };
template <> struct Kind<long long> { static constexpr char letter = 'q'; };
template <> struct Kind<unsigned long long> { static constexpr char letter = 'Q'; };
template <> struct Kind<unsigned char> { static constexpr char letter = 'B'; };

constexpr double kOnlyExact = -1;  // a tolerance: compare only where nothing may be fused
inline FILE* results() {
  static FILE* f = [] {
    const char* path = std::getenv("PROGRAM_RESULTS");
    FILE* f = std::fopen(path ? path : "/dev/null", "wb");
    if (!f) { std::perror("PROGRAM_RESULTS"); std::exit(1); }
    return f;
  }();
  return f;
}
// tolerance: relative to max(|x|, 1). It counts only where a*b+c may be fused; math: the program calls exp, sin and the like, whose last bits may
// differ, so the tolerance always counts.
template <class T>
void save(const std::string& name, const std::vector<T>& v, double tolerance = 0, bool math = false) {
  FILE* f = results();
  std::fprintf(f, "%s %c %zu %g %d\n", name.c_str(), Kind<T>::letter, v.size(), tolerance, int(math));
  std::fwrite(v.data(), sizeof(T), v.size(), f);
  std::fflush(f);
}
inline std::string at(const char* name, long long a, long long b = -1, long long c = -1) {
  std::string s = std::string(name) + "/" + std::to_string(a);
  if (b >= 0) s += "x" + std::to_string(b);
  if (c >= 0) s += "x" + std::to_string(c);
  return s;
}
inline int finish() {
  CUDA(cudaDeviceSynchronize());
  CUDA(cudaGetLastError());
  return 0;
}

struct Random {  // the same numbers on every platform
  unsigned long long s;
  explicit Random(unsigned long long seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
  unsigned next() {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return unsigned(s >> 32);
  }
  int below(int n) { return int(next() % unsigned(n)); }
  float uniform() { return float(next() >> 8) / 16777216.0f; }
};
template <class T, class F>
std::vector<T> make(size_t n, F f) {
  std::vector<T> v(n);
  for (size_t i = 0; i < n; i++) v[i] = T(f(i));
  return v;
}
inline int blocks_for(int n, int block) { return (n + block - 1) / block; }
