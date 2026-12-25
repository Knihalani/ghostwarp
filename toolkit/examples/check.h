// What the example programs use to check their own results.
#pragma once
#include <cuda_runtime.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int g_failures = 0;

// Stops the program if a runtime call fails.
#define CUDA(call)                                                                                                \
  do {                                                                                                            \
    const cudaError_t error_ = (call);                                                                            \
    if (error_ != cudaSuccess) {                                                                                  \
      std::printf("%s:%d: %s: %s\n", __FILE__, __LINE__, #call, cudaGetErrorName(error_));                        \
      std::exit(1);                                                                                               \
    }                                                                                                             \
  } while (0)

static inline void check(const char* what, bool ok) {
  std::printf("%-28s %s\n", what, ok ? "ok" : "WRONG");
  if (!ok) g_failures++;
}

template <class T>
static void check_equal(const char* what, const std::vector<T>& got, const std::vector<T>& expected) {
  size_t wrong = 0, first = 0;
  for (size_t i = 0; i < expected.size(); i++) {
    if (!(got[i] == expected[i]) && !wrong++) first = i;
  }
  check(what, wrong == 0);
  if (wrong) std::printf("  %zu of %zu differ, first at %zu: %g instead of %g\n", wrong, expected.size(), first, double(got[first]), double(expected[first]));
}

// The largest error relative to max(|expected|, 1).
template <class T>
static void check_close(const char* what, const std::vector<T>& got, const std::vector<T>& expected, double tolerance) {
  double worst = 0;
  for (size_t i = 0; i < expected.size(); i++) {
    const double e = std::fabs(double(got[i]) - double(expected[i])) / std::fmax(std::fabs(double(expected[i])), 1.0);
    if (!(e <= worst)) worst = e;  // also catches NaN
  }
  check(what, worst <= tolerance);
  std::printf("  largest error %.3g, allowed %.3g\n", worst, tolerance);
}

// Exit code of the program. Launches report their errors late, so it also asks for those.
static inline int finish() {
  CUDA(cudaDeviceSynchronize());
  CUDA(cudaGetLastError());
  return g_failures ? 1 : 0;
}
