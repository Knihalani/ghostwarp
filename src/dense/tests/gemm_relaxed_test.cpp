// The contracts that are not exact: BF16 and BF16X2 have a definition and the same bits on every machine, the faithful ones have an error bound.
#include <gtest/gtest.h>

#include <immintrin.h>

#include "base/cpu.h"
#include "dense/bf16.h"
#include "dense/operand.h"
#include "fixtures.h"
#include "runtime/pool.h"

using namespace gw;
using namespace gw::dense;
using namespace gw::dense::test;

namespace {

void use_tiles() {
  static const uint32_t id = [] {
    alignas(64) uint8_t config[64] = {1};
    for (int t = 0; t < 8; t++) { config[16 + 2 * t] = 64; config[48 + t] = 16; }
    return rt::amx_register_config(config);
  }();
  rt::amx_use_config(id);
}

// fp32 numbers of every kind, with exponents around `centre`.
float any_number(Random& random, int centre, int spread) {
  switch (random() % 40) {
    case 0: return 0.0f;
    case 1: return -0.0f;
    case 2: return std::bit_cast<float>(uint32_t(random() % 0x00800000));                    // denormal
    case 3: return std::bit_cast<float>(uint32_t(0x3f800000 + (random() % 256) * 0x8000));   // half-way between two bf16 numbers
    default: return std::ldexp(float(int64_t(random() % (1u << 25)) - (1 << 24)) / float(1 << 24), centre + int(random() % unsigned(2 * spread + 1)) - spread);
  }
}

TEST(Bf16Kernels, AllTiersGiveTheSameBits) {
  std::vector<const Bf16Kernels*> tiers;
  if (isa() >= Isa::Avx512Base) tiers.push_back(&kBf16Avx512);
  if (isa() == Isa::Amx) tiers.push_back(&kBf16Amx);
  if (tiers.empty()) GTEST_SKIP() << "this machine has only the generic kernels";
  const rt::Lead lead;
  if (isa() == Isa::Amx) use_tiles();
  Random random(1);
  for (int round = 0; round < 60; round++) {
    const int centre[] = {0, -70, 100, -120, 127};
    const int c = centre[round % 5], spread = round % 2 ? 1 : 25;
    const int64_t lanes = 1 + int64_t(random() % 32), steps = 1 + int64_t(random() % 130), line = 140;
    std::vector<float> a(32 * line), b(140 * line);
    for (auto& x : a) x = any_number(random, c, spread);
    for (auto& x : b) x = any_number(random, -c, spread);
    if (round % 7 == 0) { a[5] = INFINITY; a[6] = NAN; b[3] = -INFINITY; a[9] = 3.4e38f; b[9] = -3.402e38f; }
    for (int parts = 1; parts <= 3; parts++) {
      const size_t bytes = size_t(panel_bytes(steps, parts));
      auto buffer = [&] { return std::unique_ptr<char, decltype(&free)>(static_cast<char*>(aligned_alloc(64, bytes)), free); };
      const auto want_a = buffer(), want_b = buffer();
      uint32_t want_la[32] = {}, want_lb[32] = {};
      kBf16Generic.split_a({a.data(), line, lanes, steps, parts, want_a.get(), want_la});
      kBf16Generic.split_b({b.data(), line, lanes, steps, parts, want_b.get(), want_lb});
      alignas(64) float want[1024];
      if (parts < 3) kBf16Generic.block[parts - 1]({divide_up(steps, kGroup), want_a.get(), want_b.get(), want, nullptr, 0, nullptr, 0});
      for (const Bf16Kernels* k : tiers) {
        const auto got_a = buffer(), got_b = buffer();
        uint32_t la[32] = {}, lb[32] = {};
        k->split_a({a.data(), line, lanes, steps, parts, got_a.get(), la});
        k->split_b({b.data(), line, lanes, steps, parts, got_b.get(), lb});
        ASSERT_EQ(memcmp(got_a.get(), want_a.get(), bytes), 0) << "A, parts " << parts << " round " << round;
        ASSERT_EQ(memcmp(got_b.get(), want_b.get(), bytes), 0) << "B, parts " << parts << " round " << round;
        ASSERT_EQ(memcmp(la, want_la, sizeof(la)), 0);
        ASSERT_EQ(memcmp(lb, want_lb, sizeof(lb)), 0);
        if (parts == 3) continue;
        alignas(64) float got[1024];
        k->block[parts - 1]({divide_up(steps, kGroup), want_a.get(), want_b.get(), got, nullptr, 0, nullptr, 0});
        for (int n = 0; n < 1024; n++) ASSERT_TRUE(same_bits(got[n], want[n])) << "parts " << parts << " round " << round << " element " << n << ": " << got[n] << " instead of " << want[n];
      }
    }
  }
}

struct Shape { int64_t M, N, K; };

// Root-mean-square and maximum of |C - AB| / (|a_i| |b_j|) in units of 2^-24, against fp64.
struct Error { double rms = 0, max = 0; };
Error error_of(const Matrix<float>& a, const Matrix<float>& b, const Matrix<float>& c) {
  const int64_t M = a.rows(), N = b.cols(), K = a.cols();
  std::vector<double> na(static_cast<size_t>(M)), nb(static_cast<size_t>(N)), row(static_cast<size_t>(N));
  for (int64_t k = 0; k < K; k++) {
    for (int64_t i = 0; i < M; i++) na[size_t(i)] += double(a(i, k)) * double(a(i, k));
    for (int64_t j = 0; j < N; j++) nb[size_t(j)] += double(b(k, j)) * double(b(k, j));
  }
  Error e;
  for (int64_t i = 0; i < M; i++) {
    std::fill(row.begin(), row.end(), 0.0);
    for (int64_t k = 0; k < K; k++) {
      const double x = double(a(i, k));
      const float* const y = &b(k, 0);
      for (int64_t j = 0; j < N; j++) row[size_t(j)] += x * double(y[j]);
    }
    for (int64_t j = 0; j < N; j++) {
      const double scale = std::sqrt(na[size_t(i)] * nb[size_t(j)]) * 0x1p-24, error = std::abs(double(c(i, j)) - row[size_t(j)]);
      const double relative = scale == 0 ? (error == 0 ? 0 : INFINITY) : error / scale;
      e.rms += relative * relative / double(M * N);
      e.max = std::max(e.max, relative);
    }
  }
  e.rms = std::sqrt(e.rms);
  return e;
}

GemmDesc describe(Matrix<float>& a, Matrix<float>& b, Matrix<float>& c, Contract contract) {
  GemmDesc d;
  d.M = a.rows(); d.N = b.cols(); d.K = a.cols();
  d.A = a.source(); d.B = b.source(); d.C = c.target();
  d.contract = contract;
  return d;
}

constexpr Contract kFaithful[] = {Contract::FP32_FAITHFUL_BF16X3, Contract::FP32_FAITHFUL_INT8};

TEST(GemmFaithful, IsNoWorseThanFp32) {
  Random random(2);
  const Shape shapes[] = {{300, 280, 700}, {257, 319, 513}, {10, 500, 90}, {500, 9, 300}, {600, 600, 64}};
  const double sigmas[] = {0, 1, 3, 6};                        // 6: the largest of a thousand numbers carry almost everything
  for (const Shape& s : shapes) for (const double sigma : sigmas) {
    Matrix<float> a(s.M, s.K), b(s.K, s.N), c(s.M, s.N), chain(s.M, s.N);
    Rough rough(random, sigma);
    a.fill(rough);
    b.fill(rough);
    ASSERT_EQ(multiply(describe(a, b, chain, Contract::EXACT)), Status::OK);
    const Error fp32 = error_of(a, b, chain);
    for (const Contract contract : kFaithful) {
      Report report;
      ASSERT_EQ(multiply(describe(a, b, c, contract), &report), Status::OK);
      const Error e = error_of(a, b, c);
      EXPECT_LE(e.rms, fp32.rms * 1.1 + 0.3) << s.M << "x" << s.N << "x" << s.K << " sigma " << sigma << " contract " << int(contract);
      EXPECT_LE(e.max, fp32.max * 1.3 + 1) << s.M << "x" << s.N << "x" << s.K << " sigma " << sigma << " contract " << int(contract);
    }
  }
}

TEST(GemmFaithful, ExtremeMagnitudes) {
  // Rows and columns near both ends of the range, denormals, zeros: what tiles would flush or overflow must be found and computed otherwise.
  Random random(3);
  const int64_t M = 270, N = 260, K = 300;
  for (int kind = 0; kind < 5; kind++) {
    Matrix<float> a(M, K), b(K, N), c(M, N), chain(M, N);
    Rough rough(random, 1);
    a.fill(rough);
    b.fill(rough);
    if (kind == 0) for (int64_t k = 0; k < K; k++) { a(3, k) *= 1e-35f; a(200, k) *= 1e-42f; b(k, 7) *= 1e-37f; }                 // tiny lanes
    if (kind == 1) for (int64_t i = 0; i < M; i++) for (int64_t k = 0; k < K; k++) a(i, k) = float(a(i, k) * 1e-22f);               // products that vanish
    if (kind == 1) for (int64_t k = 0; k < K; k++) for (int64_t j = 0; j < N; j++) b(k, j) *= 1e-22f;
    if (kind == 2) for (int64_t k = 0; k < K; k++) { a(9, k) *= 1e18f; b(k, 11) *= 1e17f; }                                          // products near the end of the range
    if (kind == 3) for (int64_t i = 0; i < M; i++) for (int64_t k = 0; k < K; k++) if (random() % 3 == 0) a(i, k) = float(a(i, k)) * 1e-40f;   // denormals beside normals
    if (kind == 4) for (int64_t i = 0; i < M; i += 2) for (int64_t k = 0; k < K; k++) a(i, k) = 0;
    ASSERT_EQ(multiply(describe(a, b, chain, Contract::EXACT)), Status::OK);
    for (const Contract contract : kFaithful) {
      ASSERT_EQ(multiply(describe(a, b, c, contract)), Status::OK);
      const Error e = error_of(a, b, c), fp32 = error_of(a, b, chain);
      EXPECT_LE(e.rms, fp32.rms * 1.1 + 0.3) << "kind " << kind << " contract " << int(contract);
      EXPECT_LE(e.max, fp32.max * 1.3 + 1) << "kind " << kind << " contract " << int(contract);
    }
  }
}

TEST(GemmFaithful, InfinitiesAndNaNsStayWhereTheyBelong) {
  Random random(4);
  const int64_t n = 300;
  Matrix<float> a(n, n), b(n, n), c(n, n), chain(n, n);
  Rough rough(random, 1);
  a.fill(rough);
  b.fill(rough);
  a(5, 17) = INFINITY;
  a(100, 200) = NAN;
  b(250, 33) = -INFINITY;
  ASSERT_EQ(multiply(describe(a, b, chain, Contract::EXACT)), Status::OK);
  for (const Contract contract : {Contract::FP32_FAITHFUL_BF16X3, Contract::FP32_FAITHFUL_INT8, Contract::BF16X2, Contract::BF16}) {
    ASSERT_EQ(multiply(describe(a, b, c, contract)), Status::OK);
    for (int64_t i = 0; i < n; i++) for (int64_t j = 0; j < n; j++) {
      const float want = chain(i, j), got = c(i, j);
      if (std::isfinite(want)) ASSERT_TRUE(std::isfinite(got)) << i << "," << j << " contract " << int(contract);
      else ASSERT_TRUE(same_bits(got, want)) << i << "," << j << " contract " << int(contract) << ": " << got << " instead of " << want;
    }
  }
}

TEST(GemmFaithful, IntegersComeOutExactly) {
  // Products and sums below 2^24: every contract that is as good as fp32 must return the exact integers here only if fp32 does, and it does.
  Random random(5);
  const int64_t n = 280;
  Matrix<float> a(n, n), b(n, n), c(n, n), exact(n, n);
  a.fill([&] { return float(int(random() % 101) - 50); });
  b.fill([&] { return float(int(random() % 101) - 50); });
  ASSERT_EQ(multiply(describe(a, b, exact, Contract::EXACT)), Status::OK);
  for (const Contract contract : {Contract::FP32_FAITHFUL_BF16X3, Contract::BF16X2, Contract::BF16}) {
    ASSERT_EQ(multiply(describe(a, b, c, contract)), Status::OK);
    for (int64_t i = 0; i < n; i++) for (int64_t j = 0; j < n; j++) ASSERT_EQ(c(i, j), exact(i, j)) << int(contract);
  }
}

// The definition of BF16 and BF16X2, written down independently of the kernels.
float round_to_bf16(float x) {
  if (!std::isfinite(x) || std::abs(x) < 0x1p-126f) return std::isfinite(x) ? std::copysign(0.0f, x) : x;
  int e;
  const float m = std::frexp(x, &e);
  return std::ldexp(std::nearbyint(std::ldexp(m, 8)), e - 8);
}
float defined_element(const Matrix<float>& a, const Matrix<float>& b, int64_t i, int64_t j, int parts) {
  const int64_t K = a.cols(), range = 512;
  float total = 0;
  for (int64_t k0 = 0; k0 < K; k0 += range) {
    const int64_t end = std::min(K, k0 + range);
    float sum = 0;
    for (int64_t g = k0; g < end; g += 32) {
      const std::pair<int, int> order[] = {{1, 0}, {0, 0}, {0, 1}};
      for (int n = parts == 1 ? 1 : 0; n < (parts == 1 ? 2 : 3); n++) {
        float chain[2] = {0, 0};
        for (int64_t k = g; k < std::min(end, g + 32); k++) {
          const float a0 = round_to_bf16(a(i, k)), b0 = round_to_bf16(b(k, j));
          const float x = order[n].first ? round_to_bf16(a(i, k) - a0) : a0, y = order[n].second ? round_to_bf16(b(k, j) - b0) : b0;
          chain[k % 2] = std::fma(x, y, chain[k % 2]);
        }
        sum += chain[0] + chain[1];
      }
    }
    total = k0 == 0 ? sum : total + sum;
  }
  return total;
}
TEST(GemmBf16, FollowsItsDefinition) {
  Random random(6);
  for (const Shape& s : {Shape{70, 65, 90}, {33, 31, 1100}, {5, 200, 33}, {100, 3, 1}}) {
    Matrix<float> a(s.M, s.K, Order::Columns, 3), b(s.K, s.N), c(s.M, s.N);
    Rough rough(random, 1);
    a.fill(rough);
    b.fill(rough);
    for (int parts = 1; parts <= 2; parts++) {
      ASSERT_EQ(multiply(describe(a, b, c, parts == 1 ? Contract::BF16 : Contract::BF16X2)), Status::OK);
      for (int64_t i = 0; i < s.M; i++) for (int64_t j = 0; j < s.N; j++) ASSERT_TRUE(same_bits(c(i, j), defined_element(a, b, i, j, parts))) << parts << " parts at " << i << "," << j;
    }
  }
}

TEST(GemmRelaxed, AllFeaturesOfTheDescriptor) {
  // Compared with the plain product of the same contract: strides, factors, sums, packed operands, targets, epilogues.
  Random random(7);
  const auto one_of = [&](auto... v) { const std::common_type_t<decltype(v)...> list[] = {v...}; return list[random() % sizeof...(v)]; };
  for (int n = 0; n < 60; n++) {
    const Contract contract = one_of(Contract::FP32_FAITHFUL_BF16X3, Contract::FP32_FAITHFUL_INT8, Contract::BF16X2, Contract::BF16);
    const int64_t M = 1 + int64_t(random() % one_of(40u, 500u)), N = 1 + int64_t(random() % one_of(40u, 500u)), K = 1 + int64_t(random() % one_of(40u, 1100u));
    Matrix<float> a(M, K, one_of(Order::Rows, Order::Columns, Order::Strided), int64_t(random() % 5)), a2(M, K), b(K, N, one_of(Order::Rows, Order::Columns, Order::RowsReversed), int64_t(random() % 5));
    Matrix<float> c(M, N, one_of(Order::Rows, Order::Rows, Order::Columns, Order::Strided), int64_t(random() % 5)), c2(M, N), old(M, N), a_sum(M, K);
    Rough rough(random, 1);
    for (Matrix<float>* m : {&a, &a2, &b, &old}) m->fill(rough);
    GemmDesc d = describe(a, b, c, contract);
    d.alpha = one_of(1.0, 1.0, -0.5);
    d.beta = one_of(0.0, 1.0, 0.25);
    const bool two_sources = random() % 3 == 0, pack_a = random() % 4 == 0, pack_b = random() % 4 == 0, two_targets = random() % 4 == 0, epilogue = !two_targets && random() % 3 == 0;
    if (two_sources) { d.A.n = 2; d.A.t[1] = {a2.source().t[0].m, -1.0f}; }
    if (two_targets) { d.C.n = 2; d.C.t[1] = {c2.target().t[0].m, -2.0f}; }
    for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) c(i, j) = c2(i, j) = d.beta == 0 ? NAN : old(i, j);
    std::unique_ptr<Packed> pa, pb;
    if (pack_a) { pa = std::make_unique<Packed>(true, M, K, d.A, d.in, contract); ASSERT_EQ(pa->status, Status::OK); d.pA = &pa->m; }
    if (pack_b) { pb = std::make_unique<Packed>(false, K, N, d.B, d.in, contract); ASSERT_EQ(pb->status, Status::OK); d.pB = &pb->m; }
    if (epilogue) d.epilogue = [](void*, float* block, int64_t, int64_t, int32_t m, int32_t cols) {
      for (int32_t r = 0; r < m; r++) for (int32_t q = 0; q < cols; q++) block[r * 32 + q] += 1;
      return false;
    };
    ASSERT_EQ(multiply(d), Status::OK);
    for (int64_t i = 0; i < M; i++) for (int64_t k = 0; k < K; k++) a_sum(i, k) = two_sources ? a(i, k) - a2(i, k) : a(i, k);
    const double bits = contract == Contract::BF16 ? 0x1p-7 : 0x1p-15;
    for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) {
      double sum = 0, size = 0;
      for (int64_t k = 0; k < K; k++) { const double t = double(a_sum(i, k)) * double(b(k, j)); sum += t; size += std::abs(t); }
      const double before = d.beta == 0 ? 0 : d.beta * double(old(i, j)), slack = bits * (size + std::abs(before)) + 1e-6;
      ASSERT_NEAR(c(i, j), d.alpha * sum + before + (epilogue ? 1 : 0), slack) << n << ": " << M << "x" << N << "x" << K << " contract " << int(contract) << " at " << i << "," << j;
      if (two_targets) ASSERT_NEAR(c2(i, j), -2 * d.alpha * sum + before, 2 * slack);
    }
    ASSERT_TRUE(c.intact());
  }
}

TEST(GemmRelaxed, SixteenBitOperands) {
  Random random(8);
  const int64_t M = 90, N = 75, K = 700;
  for (const Dtype t : {Dtype::BF16, Dtype::F16}) {
    Matrix<uint16_t> a(M, K, Order::Rows, 1), b(K, N, Order::Columns), narrow_out(M, N);
    Matrix<float> fa(M, K), fb(K, N), c(M, N), want(M, N);
    const auto number = [&](float* wide) {
      const float x = float(int(random() % 255) - 127) / 64;                          // exact in both formats
      *wide = x;
      return t == Dtype::BF16 ? uint16_t(std::bit_cast<uint32_t>(x) >> 16) : _cvtss_sh(x, 0);
    };
    for (int64_t i = 0; i < M; i++) for (int64_t k = 0; k < K; k++) a(i, k) = number(&fa(i, k));
    for (int64_t k = 0; k < K; k++) for (int64_t j = 0; j < N; j++) b(k, j) = number(&fb(k, j));
    for (const Contract contract : {Contract::EXACT, Contract::BF16, Contract::BF16X2, Contract::FP32_FAITHFUL_BF16X3}) {
      ASSERT_EQ(multiply(describe(fa, fb, want, contract)), Status::OK);
      GemmDesc d = describe(fa, fb, c, contract);
      d.in = t;
      d.A = a.source();
      d.B = b.source();
      ASSERT_EQ(multiply(d), Status::OK);
      for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) ASSERT_TRUE(same_bits(c(i, j), want(i, j))) << int(contract);
      if (contract == Contract::EXACT) continue;                                     // would be another definition: sums in 16 bits
      d.out = t;
      d.C = narrow_out.target();
      ASSERT_EQ(multiply(d), Status::OK);
      for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) {
        const float x = t == Dtype::BF16 ? std::bit_cast<float>(uint32_t(narrow_out(i, j)) << 16) : _cvtsh_ss(narrow_out(i, j));
        ASSERT_NEAR(x, want(i, j), std::abs(want(i, j)) * (t == Dtype::BF16 ? 0x1p-8f : 0x1p-11f));
      }
    }
  }
}

}  // namespace
