// The exact contract: every bit is that of the scalar loop, for all shapes, strides, targets and thread counts.
#include <gtest/gtest.h>

#include <atomic>
#include <thread>

#include "base/cpu.h"
#include "dense/check.h"
#include "fixtures.h"
#include "runtime/pool.h"

using namespace gw;
using namespace gw::dense;
using namespace gw::dense::test;

namespace {

struct Case {
  int64_t M, N, K;
  Order a = Order::Rows, b = Order::Rows, c = Order::Rows;
  int64_t gap = 0;
  Rounding rounding = Rounding::FMA;
  Accum accum = Accum::SUM_THEN_ADD;
  double alpha = 1, beta = 0;
  bool pack_a = false, pack_b = false;
};
std::ostream& operator<<(std::ostream& os, const Case& c) {
  return os << c.M << "x" << c.N << "x" << c.K << " orders " << int(c.a) << int(c.b) << int(c.c) << " gap " << c.gap << " rounding " << int(c.rounding) << " accum " << int(c.accum)
            << " alpha " << c.alpha << " beta " << c.beta << " packed " << c.pack_a << c.pack_b;
}

template <class T> T reference(const Case& c, const Matrix<T>& a, const Matrix<T>& b, T old, int64_t i, int64_t j) {
  const T alpha = T(c.alpha), beta = T(c.beta);
  if (c.accum == Accum::INTO_C) {
    T sum = beta == 0 ? T(0) : beta == 1 ? old : beta * old;
    for (int64_t k = 0; k < c.K; k++) sum = step(sum, a(i, k), b(k, j), c.rounding);
    return sum;
  }
  T sum = 0;
  for (int64_t k = 0; k < c.K; k++) sum = step(sum, a(i, k), b(k, j), c.rounding);
  if (beta == 0) return alpha == 1 ? sum : alpha * sum;
  if (c.rounding == Rounding::MUL_ADD) return alpha * sum + beta * old;
  return alpha == 1 ? std::fma(beta, old, sum) : std::fma(alpha, sum, beta * old);
}

template <class T> void verify(const Case& c, uint64_t seed) {
  Random random(seed);
  Rough rough(random);
  Matrix<T> a(c.M, c.K, c.a, c.gap), b(c.K, c.N, c.b, c.gap), out(c.M, c.N, c.c, c.gap), old(c.M, c.N);
  a.fill(rough);
  b.fill(rough);
  for (int64_t i = 0; i < c.M; i++) for (int64_t j = 0; j < c.N; j++) out(i, j) = old(i, j) = c.beta == 0 ? std::numeric_limits<T>::quiet_NaN() : T(rough());
  GemmDesc d;
  d.M = c.M; d.N = c.N; d.K = c.K;
  d.in = d.out = sizeof(T) == 4 ? Dtype::F32 : Dtype::F64;
  d.A = a.source(); d.B = b.source(); d.C = out.target();
  d.rounding = c.rounding; d.accum = c.accum; d.alpha = c.alpha; d.beta = c.beta;
  std::unique_ptr<Packed> pa, pb;
  if (c.pack_a) { pa = std::make_unique<Packed>(true, c.M, c.K, d.A, d.in); d.pA = &pa->m; }
  if (c.pack_b) { pb = std::make_unique<Packed>(false, c.K, c.N, d.B, d.in); d.pB = &pb->m; }
  if (pa) ASSERT_EQ(pa->status, Status::OK);
  if (pb) ASSERT_EQ(pb->status, Status::OK);
  ASSERT_EQ(multiply(d), Status::OK) << c;
  for (int64_t i = 0; i < c.M; i++) {
    for (int64_t j = 0; j < c.N; j++) {
      const T want = reference(c, a, b, old(i, j), i, j);
      ASSERT_TRUE(same_bits(out(i, j), want)) << c << " at " << i << "," << j << ": " << out(i, j) << " instead of " << want;
    }
  }
  ASSERT_TRUE(out.intact()) << c << " wrote outside of C";
}

TEST(GemmExact, EveryBlockShape) {
  // All remainders of rows and columns against the block sizes of all tiers.
  for (int64_t m = 1; m <= 30; m++) for (int64_t n = 1; n <= 66; n += m % 3 + 1) {
    verify<float>({m, n, 5 + m % 7}, uint64_t(m * 100 + n));
    if (n < 36) verify<double>({m, n, 5 + m % 7}, uint64_t(m * 100 + n));
  }
}

TEST(GemmExact, EmptyExtents) {
  for (const auto& s : {std::array<int64_t, 3>{0, 5, 5}, {5, 0, 5}, {5, 7, 0}}) {
    verify<float>({s[0], s[1], s[2]}, 1);
    Case scaled{s[0], s[1], s[2]};
    scaled.beta = 0.7;
    verify<float>(scaled, 2);
    scaled.accum = Accum::INTO_C;
    verify<double>(scaled, 3);
  }
}

TEST(GemmExact, RandomDescriptors) {
  Random random(7);
  const auto one_of = [&](auto... v) { const std::common_type_t<decltype(v)...> list[] = {v...}; return list[random() % sizeof...(v)]; };
  for (int n = 0; n < 700; n++) {
    Case c;
    c.M = 1 + int64_t(random() % one_of(4u, 40u, 300u));
    c.N = 1 + int64_t(random() % one_of(4u, 40u, 300u));
    c.K = 1 + int64_t(random() % one_of(4u, 100u, 1200u));
    if (c.M * c.N * c.K > 4'000'000) c.K = 1 + c.K % 50;
    c.a = one_of(Order::Rows, Order::Columns, Order::RowsReversed, Order::Strided);
    c.b = one_of(Order::Rows, Order::Rows, Order::Columns, Order::RowsReversed, Order::Strided);
    c.c = one_of(Order::Rows, Order::Rows, Order::Columns, Order::RowsReversed, Order::Strided);
    c.gap = one_of(0, 0, 1, 17);
    c.rounding = one_of(Rounding::FMA, Rounding::MUL_ADD);
    c.accum = one_of(Accum::INTO_C, Accum::SUM_THEN_ADD);
    c.alpha = c.accum == Accum::INTO_C ? 1.0 : one_of(1.0, 1.0, -1.0, 0.3);
    c.beta = one_of(0.0, 0.0, 1.0, -1.0, 0.7);
    c.pack_a = random() % 4 == 0;
    c.pack_b = random() % 4 == 0;
    n % 3 ? verify<float>(c, random()) : verify<double>(c, random());
    if (HasFatalFailure()) return;
  }
}

TEST(GemmExact, LargerThanAllBlocks) {
  // More rows, columns and steps than one block of every level, with partial sums in C and apart from it.
  verify<float>({700, 1100, 900}, 1);
  Case apart{470, 1500, 800};
  apart.beta = 0.5;
  verify<float>(apart, 2);
  Case wide{40, 4500, 500, Order::Rows, Order::Columns};
  verify<float>(wide, 3);
  verify<double>({460, 530, 450, Order::Columns, Order::Columns, Order::Columns}, 4);
}

TEST(GemmExact, SpecialValuesAndDenormals) {
  const int64_t M = 20, N = 40, K = 30;
  Random random(3);
  Matrix<float> a(M, K), b(K, N), c(M, N);
  const float values[] = {0.0f, -0.0f, 1e-40f, -3e-42f, INFINITY, 1e-30f, 1.0f, -1e38f, NAN, 2e19f};
  a.fill([&] { return values[random() % 7]; });
  b.fill([&] { return values[random() % 7]; });
  a(3, 4) = NAN;
  b(5, 6) = -INFINITY;
  a(7, 7) = b(7, 7) = -1e38f;
  GemmDesc d;
  d.M = M; d.N = N; d.K = K; d.A = a.source(); d.B = b.source(); d.C = c.target();
  ASSERT_EQ(multiply(d), Status::OK);
  for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) {
    float want = 0;
    for (int64_t k = 0; k < K; k++) want = std::fma(a(i, k), b(k, j), want);
    ASSERT_TRUE(same_bits(c(i, j), want)) << i << "," << j;
  }
}

TEST(GemmExact, SumsOfSourcesAndTargets) {
  // Operands are formed first, X = sum coef_i * X_i with fma after the first term; every target receives coef * AB + beta * C_t.
  const int64_t M = 45, N = 70, K = 410;
  Random random(11);
  Rough rough(random);
  std::vector<Matrix<float>> as, bs, cs, before;
  const float ca[] = {1, -1, 0.5f}, cb[] = {-2, 1}, cc[] = {1, -1, 0.25f};
  for (int t = 0; t < 3; t++) { as.emplace_back(M, K, t == 1 ? Order::Columns : Order::Rows, t); as.back().fill(rough); }
  for (int t = 0; t < 2; t++) { bs.emplace_back(K, N, t == 1 ? Order::Columns : Order::Rows, t); bs.back().fill(rough); }
  GemmDesc d;
  d.M = M; d.N = N; d.K = K; d.beta = 1;
  for (int t = 0; t < 3; t++) d.A.t[t] = {as[size_t(t)].source().t[0].m, ca[t]};
  for (int t = 0; t < 2; t++) d.B.t[t] = {bs[size_t(t)].source().t[0].m, cb[t]};
  for (int t = 0; t < 3; t++) {
    cs.emplace_back(M, N, Order::Rows, 3 * t);
    before.emplace_back(M, N);
    for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) cs.back()(i, j) = before.back()(i, j) = float(rough());
    d.C.t[t] = {cs.back().target().t[0].m, cc[t]};
  }
  d.A.n = 3; d.B.n = 2; d.C.n = 3;
  ASSERT_EQ(multiply(d), Status::OK);
  const auto form = [](const auto& xs, const float* coef, int n, int64_t i, int64_t j) {
    float x = coef[0] * xs[0](i, j);
    for (int t = 1; t < n; t++) x = std::fma(coef[t], xs[size_t(t)](i, j), x);
    return x;
  };
  for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) {
    float sum = 0;
    for (int64_t k = 0; k < K; k++) sum = std::fma(form(as, ca, 3, i, k), form(bs, cb, 2, k, j), sum);
    for (int t = 0; t < 3; t++) {
      const float old = before[size_t(t)](i, j), want = cc[t] == 1 ? old + sum : std::fma(cc[t], sum, old);
      ASSERT_TRUE(same_bits(cs[size_t(t)](i, j), want)) << i << "," << j << " target " << t;
    }
  }
}

TEST(GemmExact, EpilogueSeesEveryElementOnce) {
  const int64_t M = 230, N = 170, K = 500;
  Random random(5);
  Rough rough(random);
  Matrix<float> a(M, K), b(K, N), plain(M, N), c(M, N);
  a.fill(rough);
  b.fill(rough);
  GemmDesc d;
  d.M = M; d.N = N; d.K = K; d.A = a.source(); d.B = b.source(); d.C = plain.target();
  ASSERT_EQ(multiply(d), Status::OK);
  struct Seen { std::vector<std::atomic<int>> count; Matrix<float>* c; int64_t N; } seen{std::vector<std::atomic<int>>(size_t(M * N)), &c, N};
  d.C = c.target();
  d.epilogue_ctx = &seen;
  d.epilogue = [](void* ctx, float* block, int64_t i, int64_t j, int32_t m, int32_t n) {
    auto& s = *static_cast<Seen*>(ctx);
    const bool store = (i + j) % 3 == 0;
    for (int32_t r = 0; r < m; r++) for (int32_t q = 0; q < n; q++) {
      s.count[size_t((i + r) * s.N + j + q)]++;
      block[r * 32 + q] = block[r * 32 + q] * 2;
      if (store) (*s.c)(i + r, j + q) = block[r * 32 + q];
    }
    if (store) for (int32_t r = 0; r < m; r++) block[r * 32] = NAN;     // must not be read any more
    return store;
  };
  ASSERT_EQ(multiply(d), Status::OK);
  for (int64_t i = 0; i < M; i++) for (int64_t j = 0; j < N; j++) {
    ASSERT_EQ(seen.count[size_t(i * N + j)], 1);
    ASSERT_TRUE(same_bits(c(i, j), 2 * plain(i, j))) << i << "," << j;
  }
}

TEST(GemmExact, InsideARegionAndFromManyThreads) {
  const int64_t M = 120, N = 90, K = 700;
  Random random(5);
  Rough rough(random);
  Matrix<float> a(M, K), b(K, N), want(M, N);
  a.fill(rough);
  b.fill(rough);
  GemmDesc d;
  d.M = M; d.N = N; d.K = K; d.A = a.source(); d.B = b.source(); d.C = want.target(); d.alpha = 0.5;
  ASSERT_EQ(multiply(d), Status::OK);
  struct Context { GemmDesc d; size_t bytes; std::vector<std::vector<float>> results; std::vector<char*> workspaces; std::atomic<int> failures{0}; } x;
  x.d = d;
  x.bytes = gemm_workspace(d);
  for (int n = 0; n < 12; n++) { x.results.emplace_back(size_t(M * N)); x.workspaces.push_back(static_cast<char*>(aligned_alloc(64, (x.bytes + 63) / 64 * 64))); }
  ASSERT_EQ(rt::parallel_for(12, 1, [](void* ctx, uint32_t begin, uint32_t end, uint32_t) {
    auto& x = *static_cast<Context*>(ctx);
    for (uint32_t n = begin; n < end; n++) {
      GemmDesc mine = x.d;
      mine.C = dst(x.results[n].data(), mine.N, 1);
      if (gemm(mine, x.workspaces[n], x.bytes) != Status::OK) x.failures++;
    }
  }, &x), rt::kNoFault);
  EXPECT_EQ(x.failures, 0);
  for (int n = 0; n < 12; n++) {
    EXPECT_EQ(memcmp(x.results[size_t(n)].data(), want.data(), size_t(M * N) * 4), 0) << n;
    free(x.workspaces[size_t(n)]);
  }
  std::vector<std::thread> threads;
  std::atomic<int> wrong{0};
  for (int t = 0; t < 4; t++) threads.emplace_back([&] {
    for (int n = 0; n < 5; n++) {
      std::vector<float> c(size_t(M * N));
      GemmDesc mine = d;
      mine.C = dst(c.data(), N, 1);
      if (multiply(mine) != Status::OK || memcmp(c.data(), want.data(), size_t(M * N) * 4) != 0) wrong++;
    }
  });
  for (auto& t : threads) t.join();
  EXPECT_EQ(wrong, 0);
}

TEST(GemmExact, RefusesBadDescriptors) {
  std::vector<float> m(10000);
  GemmDesc good;
  good.M = good.N = good.K = 10;
  good.A = src(m.data(), 10, 1); good.B = src(m.data() + 1000, 10, 1); good.C = dst(m.data() + 2000, 10, 1);
  EXPECT_EQ(multiply(good), Status::OK);
  const auto refused = [&](auto change, Status want = Status::BAD_ARG) { GemmDesc d = good; change(d); EXPECT_EQ(multiply(d), want); };
  refused([](GemmDesc& d) { d.M = -1; });
  refused([](GemmDesc& d) { d.A.t[0].m.p = nullptr; });
  refused([](GemmDesc& d) { d.A.n = 9; });
  refused([](GemmDesc& d) { d.C.n = 0; });
  refused([&](GemmDesc& d) { d.C = dst(m.data() + 99, 10, 1); });                         // the last element of A
  refused([&](GemmDesc& d) { d.C = dst(m.data() + 1005, 20, 1); });                       // rows of C in rows of B
  refused([](GemmDesc& d) { d.C.t[0].m.rs = 9; });                                        // rows of C overlap
  refused([](GemmDesc& d) { d.accum = Accum::INTO_C; d.alpha = 2; });
  refused([](GemmDesc& d) { d.out = Dtype::F64; }, Status::UNSUPPORTED);
  GemmDesc side = good;                                                                   // A, B and C side by side in one array
  side.A = src(m.data(), 30, 1); side.B = src(m.data() + 10, 30, 1); side.C = dst(m.data() + 20, 30, 1);
  EXPECT_EQ(multiply(side), Status::OK);
  alignas(64) char small[64];
  EXPECT_EQ(gemm(good, small, 0), gemm_workspace(good) ? Status::WORKSPACE_TOO_SMALL : Status::OK);
}

TEST(GemmExact, OverlapIsNeverMissed) {
  // Against the set of elements, whichever matrix begins first.
  Random random(11);
  for (int n = 0; n < 20000; n++) {
    struct View { int64_t at, rows, cols, rs, cs; };
    const int64_t period = 1 + int64_t(random() % 12);
    const auto view = [&](bool same_period) {
      const int64_t row = same_period ? period : 1 + int64_t(random() % 12);
      View v{200 + int64_t(random() % 40), 1 + int64_t(random() % 6), 1 + int64_t(random() % 6), random() % 2 ? row : -row, 1};
      if (random() % 2) { std::swap(v.rs, v.cs); std::swap(v.rows, v.cols); }
      return v;
    };
    const bool same_period = random() % 2;
    const View a = view(same_period), b = view(same_period);
    std::vector<bool> used(500);
    for (int64_t i = 0; i < a.rows; i++) for (int64_t j = 0; j < a.cols; j++) used[size_t(a.at + i * a.rs + j * a.cs)] = true;
    bool shared = false;
    for (int64_t i = 0; i < b.rows; i++) for (int64_t j = 0; j < b.cols; j++) shared |= used[size_t(b.at + i * b.rs + j * b.cs)];
    const auto footprint = [&](const View& v) { return Footprint::of(reinterpret_cast<const float*>(4 * v.at), v.rows, v.cols, v.rs, v.cs, 4); };
    const bool found = overlap(footprint(a), footprint(b));
    if (shared) ASSERT_TRUE(found) << n;
    ASSERT_EQ(found, overlap(footprint(b), footprint(a))) << n;
  }
}

TEST(GemmExact, AFaultInAnOperandIsReported) {
  const int64_t n = 300;
  Guarded<float> a(n * n);
  std::vector<float> b(size_t(n * n)), c(size_t(n * n));
  GemmDesc d;
  d.M = d.N = d.K = n;
  d.A = src(a.data() + 5000, n, 1); d.B = src(b.data(), n, 1); d.C = dst(c.data(), n, 1);
  EXPECT_EQ(multiply(d), Status::FAULT);
  d.A = src(a.data(), n, 1);
  EXPECT_EQ(multiply(d), Status::OK);
}

}  // namespace
