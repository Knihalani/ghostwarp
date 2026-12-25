// fft_test.cpp - transforms against the definition in long double, for many lengths, all types, strides, ranks and in place.
#include <cmath>
#include <complex>
#include <memory>
#include <random>
#include <vector>

#include "ghostwarp/prim.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::prim;

namespace {

using Exact = std::complex<long double>;

// By the definition, with reduced angles; any stride. sign -1 forward.
void reference_line(std::vector<Exact>& data, size_t offset, size_t stride, size_t n, int sign) {
  constexpr long double kTwoPi = 6.28318530717958647692528676655900577L;
  std::vector<Exact> in(n), roots(n);
  for (size_t i = 0; i < n; i++) in[i] = data[offset + i * stride], roots[i] = std::polar(1.0L, sign * kTwoPi * (long double)i / (long double)n);
  for (size_t k = 0; k < n; k++) {
    Exact sum = 0;
    for (size_t j = 0; j < n; j++) sum += in[j] * roots[j * k % n];
    data[offset + k * stride] = sum;
  }
}
// A power of two times a small number, by decimation: for lengths where n^2 is too much.
void reference_fast(std::vector<Exact>& x, int sign) {
  const size_t n = x.size();
  if (n % 2 || n <= 64) return reference_line(x, 0, 1, n, sign);
  std::vector<Exact> even(n / 2), odd(n / 2);
  for (size_t i = 0; i < n / 2; i++) even[i] = x[2 * i], odd[i] = x[2 * i + 1];
  reference_fast(even, sign);
  reference_fast(odd, sign);
  for (size_t k = 0; k < n / 2; k++) {
    const Exact t = std::polar(1.0L, sign * 6.28318530717958647692528676655900577L * (long double)k / (long double)n) * odd[k];
    x[k] = even[k] + t, x[k + n / 2] = even[k] - t;
  }
}
void reference(std::vector<Exact>& data, const std::vector<int64_t>& n, int sign) {
  if (n.size() == 1) return reference_fast(data, sign);
  size_t stride = 1;
  for (size_t a = n.size(); a-- > 0;) {
    const size_t length = size_t(n[a]);
    for (size_t i = 0; i < data.size(); i++) if (i / stride % length == 0) reference_line(data, i, stride, length, sign);
    stride *= length;
  }
}

struct PlanDeleter { void operator()(FftPlan* p) const { fft_destroy(p); } };
using Plan = std::unique_ptr<FftPlan, PlanDeleter>;
Plan make_plan(const std::vector<int64_t>& n, FftType type, int64_t istride, int64_t idist, int64_t ostride, int64_t odist, int64_t batch) {
  FftPlan* p = nullptr;
  EXPECT_EQ(fft_plan(&p, uint32_t(n.size()), n.data(), type, istride, idist, ostride, odist, batch), GW_OK);
  return Plan(p);
}
gwResult execute(const Plan& p, const void* in, void* out, bool inverse) {
  std::vector<char> scratch(fft_scratch(p.get()));
  return fft_exec(Ctx{scratch.data(), scratch.size(), 0}, p.get(), in, out, inverse);
}

template <class T> struct Types;
template <> struct Types<float> { static constexpr FftType c2c = FftType::C2C, r2c = FftType::R2C, c2r = FftType::C2R; static constexpr double tolerance = 4e-7; };
template <> struct Types<double> { static constexpr FftType c2c = FftType::Z2Z, r2c = FftType::D2Z, c2r = FftType::Z2D; static constexpr double tolerance = 8e-16; };

template <class T> class Fft : public ::testing::Test {
 protected:
  using C = std::complex<T>;
  static constexpr double kTolerance = Types<T>::tolerance;

  static size_t product(const std::vector<int64_t>& n) { size_t p = 1; for (int64_t x : n) p *= size_t(x); return p; }

  // Relative root mean square error of `count` elements.
  template <class Get> static double error(const std::vector<Exact>& exact, Get&& get) {
    long double difference = 0, norm = 0;
    for (size_t i = 0; i < exact.size(); i++) difference += std::norm(Exact(get(i)) - exact[i]), norm += std::norm(exact[i]);
    return double(std::sqrt(difference / norm));
  }
  static double tolerance(const std::vector<int64_t>& n) { return kTolerance * (1 + std::log2(double(product(n)))); }

  // Batched complex transform with strides; checks that gaps stay as they are.
  void complex_case(const std::vector<int64_t>& n, int64_t batch, int64_t stride, int64_t gap, bool inverse, bool in_place) {
    const size_t size = product(n);
    const int64_t dist = int64_t(size) * stride + gap;
    std::vector<C> in(size_t(dist * batch)), out(in.size(), C(7, 7));
    std::normal_distribution<double> normal;
    for (C& x : in) x = C(T(normal(rng)), T(normal(rng)));
    const std::vector<C> original = in;
    const Plan p = make_plan(n, Types<T>::c2c, stride, dist, stride, dist, batch);
    ASSERT_EQ(execute(p, in.data(), in_place ? in.data() : out.data(), inverse), GW_OK);
    const std::vector<C>& result = in_place ? in : out;
    if (!in_place) ASSERT_EQ(in, original);
    for (int64_t b = 0; b < batch; b++) {
      std::vector<Exact> exact(size);
      for (size_t i = 0; i < size; i++) exact[i] = Exact(original[size_t(b * dist) + i * size_t(stride)]);
      reference(exact, n, inverse ? 1 : -1);
      ASSERT_LT(error(exact, [&](size_t i) { return result[size_t(b * dist) + i * size_t(stride)]; }), tolerance(n)) << "n " << n[0] << " batch " << b;
    }
    for (size_t i = 0; i < result.size(); i++) {
      const size_t within = i % size_t(dist);
      if (within % size_t(stride) || within / size_t(stride) >= size) ASSERT_EQ(result[i], in_place ? original[i] : C(7, 7)) << "gap " << i;
    }
  }

  // Real to complex and back.
  void real_case(const std::vector<int64_t>& n, int64_t batch, bool in_place) {
    const size_t size = product(n), last = size_t(n.back()), half = last / 2 + 1, rows = size / last, row = in_place ? 2 * half : last;
    std::vector<T> real(rows * row * size_t(batch));
    std::vector<C> spectrum(rows * half * size_t(batch));
    std::normal_distribution<double> normal;
    for (T& x : real) x = T(normal(rng));
    const std::vector<T> original = real;
    const int64_t real_dist = int64_t(rows * row), complex_dist = int64_t(rows * half);
    const Plan forward = make_plan(n, Types<T>::r2c, 1, real_dist, 1, complex_dist, batch), back = make_plan(n, Types<T>::c2r, 1, complex_dist, 1, real_dist, batch);
    C* out = in_place ? reinterpret_cast<C*>(real.data()) : spectrum.data();
    ASSERT_EQ(execute(forward, real.data(), out, false), GW_OK);
    if (!in_place) ASSERT_EQ(real, original);
    for (size_t b = 0; b < size_t(batch); b++) {
      std::vector<Exact> exact(size), kept;
      for (size_t i = 0; i < size; i++) exact[i] = original[b * rows * row + i / last * row + i % last];
      reference(exact, n, -1);
      for (size_t r = 0; r < rows; r++) for (size_t k = 0; k < half; k++) kept.push_back(exact[r * last + k]);
      ASSERT_LT(error(kept, [&](size_t i) { return out[b * rows * half + i]; }), tolerance(n)) << "n " << n[0] << " batch " << b;
    }
    const std::vector<C> before(out, out + spectrum.size());
    std::vector<T> result(real.size());
    T* to = in_place ? real.data() : result.data();
    ASSERT_EQ(execute(back, out, to, true), GW_OK);
    if (!in_place) ASSERT_EQ(spectrum, before);
    for (size_t i = 0; i < real.size(); i++)
      if (i % row < last) ASSERT_NEAR(to[i], original[i] * T(size), tolerance(n) * 20 * double(size)) << "n " << n[0] << " element " << i;
  }

  std::mt19937_64 rng{42};
};
using RealTypes = ::testing::Types<float, double>;
TYPED_TEST_SUITE(Fft, RealTypes);

TYPED_TEST(Fft, EveryLengthUpTo150) {
  for (int64_t n = 1; n <= 150; n++) this->complex_case({n}, n % 5 == 0 ? 19 : 1 + n % 3, 1, 0, n % 2, false);
}
TYPED_TEST(Fft, LongerLengths) {
  for (int64_t n : {256, 448, 500, 512, 1000, 1009, 1024, 2310, 4096, 8192, 16384}) this->complex_case({n}, n < 1100 ? 17 : 1, 1, 0, false, false);
  this->complex_case({3 * 16384}, 1, 1, 0, true, true);
  this->complex_case({1 << 17}, 1, 1, 0, false, false);
  this->complex_case({1 << 14}, 3, 2, 5, true, false);
}
TYPED_TEST(Fft, StridesBatchesInPlace) {
  for (int64_t n : {1, 6, 64, 90}) {
    for (int64_t batch : {1, 16, 21}) {
      this->complex_case({n}, batch, 1, 3, false, true);
      this->complex_case({n}, batch, 3, 2, true, false);
      this->complex_case({n}, batch, 2, 0, false, true);
    }
  }
}
TYPED_TEST(Fft, LinesSideBySide) {  // stride = batch, distance 1
  const int64_t n = 48, batch = 37;
  using C = std::complex<TypeParam>;
  std::vector<C> in(size_t(n * batch)), out(in.size()), rows(in.size()), expected(in.size());
  std::normal_distribution<double> normal;
  for (C& x : in) x = C(TypeParam(normal(this->rng)), TypeParam(normal(this->rng)));
  for (int64_t j = 0; j < n; j++) for (int64_t b = 0; b < batch; b++) rows[size_t(b * n + j)] = in[size_t(j * batch + b)];
  ASSERT_EQ(execute(make_plan({n}, Types<TypeParam>::c2c, batch, 1, batch, 1, batch), in.data(), out.data(), false), GW_OK);
  ASSERT_EQ(execute(make_plan({n}, Types<TypeParam>::c2c, 1, n, 1, n, batch), rows.data(), expected.data(), false), GW_OK);
  for (int64_t j = 0; j < n; j++) for (int64_t b = 0; b < batch; b++) ASSERT_EQ(out[size_t(j * batch + b)], expected[size_t(b * n + j)]);
}
TYPED_TEST(Fft, SeveralDimensions) {
  this->complex_case({8, 8}, 1, 1, 0, false, false);
  this->complex_case({5, 33}, 3, 1, 2, true, true);
  this->complex_case({64, 48}, 2, 2, 0, false, false);
  this->complex_case({4, 6, 10}, 2, 1, 0, false, true);
  this->complex_case({3, 1, 7, 2}, 1, 1, 0, true, false);
}
TYPED_TEST(Fft, RealTransforms) {
  for (bool in_place : {false, true}) {
    for (int64_t n : {1, 2, 3, 8, 15, 64, 101, 1000}) this->real_case({n}, n % 2 ? 33 : 5, in_place);
    this->real_case({16384}, 2, in_place);
    this->real_case({12, 10}, 3, in_place);
    this->real_case({9, 15}, 1, in_place);
    this->real_case({6, 5, 8}, 2, in_place);
  }
}
TEST(FftErrors, BadPlansAndLayouts) {
  FftPlan* p = nullptr;
  const int64_t n = 8, zero = 0;
  EXPECT_EQ(fft_plan(&p, 0, &n, FftType::C2C, 1, 8, 1, 8, 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(fft_plan(&p, 1, &zero, FftType::C2C, 1, 8, 1, 8, 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(fft_plan(&p, 1, &n, FftType::C2C, 1, 8, 1, 8, 0), GW_ERROR_INVALID_VALUE);
  const Plan strided = make_plan({8}, FftType::C2C, 1, 8, 2, 16, 1);
  std::vector<std::complex<float>> x(16);
  EXPECT_EQ(execute(strided, x.data(), x.data(), false), GW_ERROR_INVALID_VALUE) << "in place with different strides";
  EXPECT_EQ(fft_exec(Ctx{}, strided.get(), x.data(), x.data() + 8, false), GW_ERROR_INVALID_VALUE) << "no scratch";
}

}  // namespace
