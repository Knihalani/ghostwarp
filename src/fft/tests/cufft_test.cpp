// The cuFFT interface: layouts, in-place rules, handles and errors, against a direct DFT.
#include "fft/cufft.h"

#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <random>
#include <vector>

#include "ghostwarp/ghostwarp.h"

namespace {
using C = std::complex<float>;
using Z = std::complex<double>;

// Direct DFT along every axis of a contiguous array.
std::vector<Z> dft(std::vector<Z> x, const std::vector<int>& n, int sign) {
  size_t s = 1;
  for (size_t a = n.size(); a-- > 0;) {
    std::vector<Z> y(x.size());
    for (size_t i = 0; i < x.size(); i++) {
      const size_t k = i / s % size_t(n[a]), base = i - k * s;
      for (int j = 0; j < n[a]; j++) y[i] += x[base + size_t(j) * s] * std::polar(1.0, sign * 2 * M_PI * double(size_t(j) * k % size_t(n[a])) / n[a]);
    }
    x = y;
    s *= size_t(n[a]);
  }
  return x;
}
std::vector<Z> noise(size_t n, bool real) {
  std::mt19937 g(uint32_t(n) + 7);
  std::uniform_real_distribution<double> u(-1, 1);
  std::vector<Z> x(n);
  for (Z& v : x) v = Z(u(g), real ? 0 : u(g));
  return x;
}
// The transforms run as native launches. While the build still contains the skeleton of the runtime, there is nothing to run them on.
gwResult probe() { return gwLaunchNative([](void*) -> gwResult { return GW_OK; }, nullptr, 0, nullptr, 0, nullptr); }
#define NEEDS_RUNTIME() do { if (probe() == GW_ERROR_NOT_IMPLEMENTED) GTEST_SKIP() << "this build has no runtime"; } while (0)
void sync() { ASSERT_EQ(gwStreamSync(nullptr), GW_OK); }
template <class V> double error(const V& got, const std::vector<Z>& want, size_t n) {
  double e = 0, q = 0;
  for (size_t i = 0; i < n; i++) { e += std::norm(Z(got[i]) - want[i]); q += std::norm(want[i]); }
  return std::sqrt(e / q);
}

TEST(CuFft, ComplexAllRanksAndDirections) {
  NEEDS_RUNTIME();
  for (const std::vector<int>& n : {std::vector<int>{360}, {24, 35}, {6, 10, 14}}) {
    size_t total = 1;
    for (int v : n) total *= size_t(v);
    cufftHandle p;
    if (n.size() == 1) { ASSERT_EQ(cufftPlan1d(&p, n[0], CUFFT_C2C, 1), CUFFT_SUCCESS); }
    if (n.size() == 2) { ASSERT_EQ(cufftPlan2d(&p, n[0], n[1], CUFFT_C2C), CUFFT_SUCCESS); }
    if (n.size() == 3) { ASSERT_EQ(cufftPlan3d(&p, n[0], n[1], n[2], CUFFT_C2C), CUFFT_SUCCESS); }
    const std::vector<Z> x = noise(total, false);
    for (int dir : {CUFFT_FORWARD, CUFFT_INVERSE}) {
      std::vector<C> in(x.begin(), x.end()), out(total);
      ASSERT_EQ(cufftExecC2C(p, reinterpret_cast<cufftComplex*>(in.data()), reinterpret_cast<cufftComplex*>(out.data()), dir), CUFFT_SUCCESS);
      sync();
      EXPECT_LT(error(out, dft(x, n, dir), total), 5e-7);
      ASSERT_EQ(cufftExecC2C(p, reinterpret_cast<cufftComplex*>(in.data()), reinterpret_cast<cufftComplex*>(in.data()), dir), CUFFT_SUCCESS);
      sync();
      EXPECT_LT(error(in, dft(x, n, dir), total), 5e-7);
    }
    EXPECT_EQ(cufftDestroy(p), CUFFT_SUCCESS);
  }
}

// In place, the rows of the real side are padded to 2 * (n/2 + 1); out of place they are contiguous.
TEST(CuFft, RealInAndOutOfPlace) {
  NEEDS_RUNTIME();
  const std::vector<int> n = {10, 27};
  const size_t rows = 10, cols = 27, half = 14;
  const std::vector<Z> x = noise(rows * cols, true), X = dft(x, n, -1);
  cufftHandle f, b;
  ASSERT_EQ(cufftPlan2d(&f, 10, 27, CUFFT_D2Z), CUFFT_SUCCESS);
  ASSERT_EQ(cufftPlan2d(&b, 10, 27, CUFFT_Z2D), CUFFT_SUCCESS);
  std::vector<double> packed(rows * cols), padded(rows * 2 * half);
  for (size_t i = 0; i < rows * cols; i++) packed[i] = padded[i / cols * 2 * half + i % cols] = x[i].real();
  std::vector<Z> spec(rows * half);
  ASSERT_EQ(cufftExecD2Z(f, packed.data(), reinterpret_cast<cufftDoubleComplex*>(spec.data())), CUFFT_SUCCESS);
  ASSERT_EQ(cufftExecD2Z(f, padded.data(), reinterpret_cast<cufftDoubleComplex*>(padded.data())), CUFFT_SUCCESS);
  sync();
  const Z* in_place = reinterpret_cast<Z*>(padded.data());
  for (size_t r = 0; r < rows; r++)
    for (size_t k = 0; k < half; k++) {
      ASSERT_LT(std::abs(spec[r * half + k] - X[r * cols + k]), 1e-12);
      ASSERT_LT(std::abs(in_place[r * half + k] - X[r * cols + k]), 1e-12);
    }
  ASSERT_EQ(cufftExecZ2D(b, reinterpret_cast<cufftDoubleComplex*>(padded.data()), padded.data()), CUFFT_SUCCESS);
  std::vector<double> back(rows * cols);
  ASSERT_EQ(cufftExecZ2D(b, reinterpret_cast<cufftDoubleComplex*>(spec.data()), back.data()), CUFFT_SUCCESS);
  sync();
  for (size_t i = 0; i < rows * cols; i++) {
    ASSERT_NEAR(back[i] / double(rows * cols), x[i].real(), 1e-13);
    ASSERT_NEAR(padded[i / cols * 2 * half + i % cols] / double(rows * cols), x[i].real(), 1e-13);
  }
  cufftDestroy(f); cufftDestroy(b);
}

TEST(CuFft, AdvancedLayoutStreamAndWorkArea) {
  NEEDS_RUNTIME();
  int n[1] = {60}, ie[1] = {64}, oe[1] = {61};
  const int batch = 7, is = 7, os = 2;                  // input: interleaved batches; output: stride 2, distance 130
  cufftHandle p;
  ASSERT_EQ(cufftCreate(&p), CUFFT_SUCCESS);
  EXPECT_EQ(cufftSetAutoAllocation(p, 0), CUFFT_SUCCESS);
  size_t work = 1, again = 2;
  ASSERT_EQ(cufftMakePlanMany(p, 1, n, ie, is, 1, oe, os, 130, CUFFT_C2C, batch, &work), CUFFT_SUCCESS);
  EXPECT_EQ(cufftGetSize(p, &again), CUFFT_SUCCESS);
  EXPECT_EQ(work, again);
  std::vector<char> area(work + 64);
  EXPECT_EQ(cufftSetWorkArea(p, area.data()), CUFFT_SUCCESS);
  gwStream s;
  ASSERT_EQ(gwStreamCreate(&s), GW_OK);
  EXPECT_EQ(cufftSetStream(p, reinterpret_cast<cudaStream_t>(s)), CUFFT_SUCCESS);
  const std::vector<Z> x = noise(size_t(64 * is), false);
  std::vector<C> in(x.begin(), x.end()), out(size_t(130 * batch), C(77, 77));
  ASSERT_EQ(cufftExecC2C(p, reinterpret_cast<cufftComplex*>(in.data()), reinterpret_cast<cufftComplex*>(out.data()), CUFFT_FORWARD), CUFFT_SUCCESS);
  ASSERT_EQ(gwStreamSync(s), GW_OK);
  for (int b = 0; b < batch; b++) {
    std::vector<Z> line;
    std::vector<C> got;
    for (int j = 0; j < 60; j++) { line.push_back(Z(in[size_t(b + j * is)])); got.push_back(out[size_t(b * 130 + j * os)]); }
    EXPECT_LT(error(got, dft(line, {60}, -1), 60), 5e-7);
    EXPECT_EQ(out[size_t(b * 130 + 1)], C(77, 77));     // the gaps stay as they were
  }
  EXPECT_EQ(cufftDestroy(p), CUFFT_SUCCESS);
  EXPECT_EQ(gwStreamDestroy(s), GW_OK);
}

TEST(CuFft, Errors) {
  cufftHandle p;
  size_t w;
  EXPECT_EQ(cufftPlan1d(nullptr, 8, CUFFT_C2C, 1), CUFFT_INVALID_VALUE);
  EXPECT_EQ(cufftPlan1d(&p, 0, CUFFT_C2C, 1), CUFFT_INVALID_SIZE);
  EXPECT_EQ(cufftPlan1d(&p, 8, cufftType(1), 1), CUFFT_INVALID_TYPE);
  EXPECT_EQ(cufftDestroy(12345), CUFFT_INVALID_PLAN);
  ASSERT_EQ(cufftPlan1d(&p, 8, CUFFT_C2C, 1), CUFFT_SUCCESS);
  float2 a[8] = {}, b[8];
  EXPECT_EQ(cufftExecC2C(p, a, b, 0), CUFFT_INVALID_VALUE);
  EXPECT_EQ(cufftExecC2C(p, nullptr, b, CUFFT_FORWARD), CUFFT_INVALID_VALUE);
  EXPECT_EQ(cufftExecR2C(p, &a[0].x, b), CUFFT_INVALID_TYPE);
  EXPECT_EQ(cufftMakePlan1d(p, 8, CUFFT_C2C, 1, &w), CUFFT_INVALID_PLAN);
  EXPECT_EQ(cufftDestroy(p), CUFFT_SUCCESS);
  EXPECT_EQ(cufftDestroy(p), CUFFT_INVALID_PLAN);
}
}  // namespace
