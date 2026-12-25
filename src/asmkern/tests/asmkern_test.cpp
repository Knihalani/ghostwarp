// Every kernel, assembly and intrinsics, against the plain C++ of reference.h: random lengths, special values, guard zones around every output, and the
// registers that the ABI wants preserved.
#include "asmkern/asmkern.h"
#include "asmkern/radix_pairs.h"
#include "asmkern/reference.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <memory>
#include <numeric>
#include <random>
#include <vector>

#include <gtest/gtest.h>

namespace {
using namespace gw::asmkern;
constexpr int kRounds = 300;

struct Rng {
  std::mt19937_64 g{12345};
  uint64_t u() { return g(); }
  int64_t below(int64_t n) { return int64_t(g() % uint64_t(n)); }
  // mostly ordinary numbers; one in 16 is a zero, a denormal, an infinity, a NaN or huge
  template <class T> T real(bool special) {
    const uint64_t r = g();
    if (special && r % 16 == 0) {
      static const T s[] = {T(0), T(-0.0), std::numeric_limits<T>::denorm_min(), -std::numeric_limits<T>::min(), std::numeric_limits<T>::infinity(), std::numeric_limits<T>::quiet_NaN(), std::numeric_limits<T>::max(), -std::numeric_limits<T>::max()};
      return s[(r >> 8) % 8];
    }
    return std::ldexp(T(int64_t(r >> 11)) * T(1.0 / (1ll << 52)) - T(1), int((r & 63) % 12) - 6);
  }
};
// NaNs count as equal whatever their payload: which operand's payload survives depends on the operand order, which IEEE 754 leaves open
template <class T> ::testing::AssertionResult same(const std::vector<T>& a, const std::vector<T>& b) {
  for (size_t i = 0; i < a.size(); i++)
    if (memcmp(&a[i], &b[i], sizeof(T)) && !(a[i] != a[i] && b[i] != b[i])) return ::testing::AssertionFailure() << "element " << i << ": " << a[i] << " instead of " << b[i];
  return ::testing::AssertionSuccess();
}
template <class T> T* aligned(std::vector<T>& v) { return (T*)((uintptr_t(v.data()) + 63) & ~uintptr_t(63)); }

// calls f with known values in the callee-saved registers and reports whether they survived
template <class F, class... A> bool preserves(F f, A... a) {
  uint64_t before[5] = {0x1111, 0x2222, 0x3333, 0x4444, 0x5555}, after[5];
  uint64_t args[8] = {(uint64_t)(a)...}, *args_p = args, *before_p = before, *after_p = after;
  asm volatile(
      "mov %%rsp, %%r11; sub $256, %%rsp; and $-64, %%rsp\n"     // below the red zone, aligned
      "mov %%r11, 0(%%rsp); mov %[after], 8(%%rsp); mov %%rbx, 16(%%rsp); mov %%rbp, 24(%%rsp); mov %%r12, 32(%%rsp); mov %%r13, 40(%%rsp); mov %%r14, 48(%%rsp); mov %%r15, 56(%%rsp)\n"
      "mov %[args], %%r10; mov 0(%[before]), %%rbx; mov 8(%[before]), %%r12; mov 16(%[before]), %%r13; mov 24(%[before]), %%r14; mov 32(%[before]), %%r15\n"
      "mov 0(%%r10), %%rdi; mov 8(%%r10), %%rsi; mov 16(%%r10), %%rdx; mov 24(%%r10), %%rcx; mov 32(%%r10), %%r8; mov 40(%%r10), %%r9\n"
      "call *%%rax\n"
      "mov 8(%%rsp), %%rax; mov %%rbx, 0(%%rax); mov %%r12, 8(%%rax); mov %%r13, 16(%%rax); mov %%r14, 24(%%rax); mov %%r15, 32(%%rax)\n"
      "mov 16(%%rsp), %%rbx; mov 24(%%rsp), %%rbp; mov 32(%%rsp), %%r12; mov 40(%%rsp), %%r13; mov 48(%%rsp), %%r14; mov 56(%%rsp), %%r15; mov 0(%%rsp), %%rsp\n"
      : "+a"(f), [after] "+d"(after_p), [args] "+S"(args_p), [before] "+D"(before_p) :
      : "rcx", "r8", "r9", "r10", "r11", "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
  return !memcmp(before, after, sizeof before);
}

struct Case { const char* name; const Kernels& (*table)(); };
class AsmKern : public ::testing::TestWithParam<Case> {
 protected:
  const Kernels& K = GetParam().table();
  Rng rng;
};

template <class T> void test_gemm(gwa_gemm_fn f, Rng& rng) {
  if (!f) GTEST_SKIP() << "no AVX-512";
  constexpr int NR = 128 / sizeof(T);
  for (int round = 0; round < kRounds; round++) {
    const int64_t kc = round < 20 ? round : rng.below(200), ldc = NR + rng.below(40);
    std::vector<T> a(kc * 14 + 1), bs(kc * NR + 64), c(14 * ldc + 32);
    T* b = aligned(bs);
    for (auto& x : a) x = rng.real<T>(round & 1);
    for (int64_t i = 0; i < kc * NR; i++) b[i] = rng.real<T>(round & 1);
    for (auto& x : c) x = rng.real<T>(round & 1);
    std::vector<T> want = c;
    ref::gemm<T>(kc, a.data(), b, want.data() + 7, ldc * sizeof(T));
    f(kc, a.data(), b, c.data() + 7, ldc * sizeof(T), b);
    ASSERT_TRUE(same(c, want)) << "kc " << kc;
    ASSERT_TRUE(preserves(f, kc, a.data(), b, c.data() + 7, ldc * sizeof(T), b));
  }
}
TEST_P(AsmKern, Sgemm) { test_gemm<float>(K.sgemm_14x32, rng); }
TEST_P(AsmKern, Dgemm) { test_gemm<double>(K.dgemm_14x16, rng); }

void test_star(gwa_star_fn f, int kind, Rng& rng) {
  if (!f) GTEST_SKIP() << "no AVX-512";
  for (int round = 0; round < kRounds; round++) {
    const int64_t n = round < 24 ? round : rng.below(150), row = (n + 4) * 16, total = 7 * row + 2 * n + 64;
    std::vector<float> got_s(total + 16), want_s(total + 16);
    float *got = aligned(got_s), *want = aligned(want_s);
    for (int64_t i = 0; i < total; i++) got[i] = want[i] = rng.real<float>(round & 1);
    int32_t idx[16];
    for (auto& x : idx) x = int32_t(rng.below(17));   // lanes of b, or 16: the entering cell
    const float coef[4] = {0.2f, -4.f, 0.25f, 0};
    const auto args = [&](float* m) { float* p = m + 32; const auto r = [&](int q) { return p + q * row; }; return gwa_star_row{r(0), r(1), r(2), r(3), r(4), r(5), r(6), m + 7 * row + 32, m + 7 * row + 32 + n, idx, coef}; };
    const gwa_star_row g = args(got), w = args(want);
    f(&g, n);
    ref::star(kind, &w, n);
    ASSERT_TRUE(same(std::vector<float>(got, got + total), std::vector<float>(want, want + total))) << "n " << n;
    ASSERT_TRUE(preserves(f, &g, n));
  }
}
TEST_P(AsmKern, StarJacobi) { test_star(K.star_jacobi, 0, rng); }
TEST_P(AsmKern, StarHeat5) { test_star(K.star_heat5, 1, rng); }

TEST_P(AsmKern, Life) {
  if (!K.life_b3s23) GTEST_SKIP() << "no AVX-512 VBMI2";
  for (int round = 0; round < 60; round++) {
    const int64_t rows = 2 + 2 * (round < 20 ? round : rng.below(40)), col = (rows + 5) * 8, pi = 1 + rng.below(5), po = 1 + rng.below(5), total = 7 * col + rows * (pi + po) + 32;
    std::vector<uint64_t> got_s(total + 8), want_s(total + 8);
    uint64_t *got = aligned(got_s), *want = aligned(want_s);
    for (int64_t i = 0; i < total; i++) got[i] = want[i] = round & 1 ? rng.u() : rng.u() & rng.u() & rng.u();
    int64_t idx[8];
    for (auto& x : idx) x = rng.below(9);
    const auto args = [&](uint64_t* m) { const auto r = [&](int q) { return m + q * col + 16; }; return gwa_life_col{r(0), r(1), r(2), r(3), r(4), r(5), r(6), m + 7 * col + 8, pi, m + 7 * col + 16 + rows * pi, po, idx}; };
    const gwa_life_col g = args(got), w = args(want);
    K.life_b3s23(&g, rows);
    ref::life_b3s23(&w, rows);
    ASSERT_EQ(std::vector<uint64_t>(got, got + total), std::vector<uint64_t>(want, want + total)) << "rows " << rows;
    ASSERT_TRUE(preserves(K.life_b3s23, &g, rows));
  }
}

TEST_P(AsmKern, Scatter) {
  if (!K.scatter_kv) GTEST_SKIP() << "no AVX-512";
  for (int round = 0; round < kRounds; round++) {
    const int64_t n = round < 20 ? round : rng.below(3000);
    const int bits = 1 + int(rng.below(11)), shift = int(rng.below(33 - bits));
    const uint64_t mask = ((1ull << bits) - 1) << shift;
    std::vector<uint32_t> k(n + 1), v(n + 1), o(size_t(1) << bits), dk(n + 2, 7), dv(n + 2, 7), dk1 = dk, dv1 = dv;
    std::vector<uint64_t> kv(n + 1), d(n + 2, 7), d1 = d;
    const uint32_t keep = round % 3 ? ~0u : 0x01010101u;   // every third round has few distinct keys
    for (int64_t i = 0; i < n; i++) { k[i] = uint32_t(rng.u()) & keep; v[i] = uint32_t(rng.u()); kv[i] = k[i] | uint64_t(v[i]) << 32; o[ref::digit(k[i], mask)]++; }
    uint32_t s = 1;                                    // slot 0 and slot n + 1 are guards
    for (auto& x : o) { const uint32_t c = x; x = s; s += c; }
    auto oa = o, ob = o;
    K.scatter_pack(k.data(), v.data(), n, mask, oa.data(), d.data()); ref::scatter_pack(k.data(), v.data(), n, mask, ob.data(), d1.data());
    ASSERT_EQ(d, d1); ASSERT_EQ(oa, ob); oa = ob = o; std::fill(d.begin(), d.end(), 7); d1 = d;
    K.scatter_kv(kv.data(), n, mask, oa.data(), d.data()); ref::scatter_kv(kv.data(), n, mask, ob.data(), d1.data());
    ASSERT_EQ(d, d1); ASSERT_EQ(oa, ob); oa = ob = o;
    K.scatter_unpack(kv.data(), n, mask, oa.data(), dk.data(), dv.data()); ref::scatter_unpack(kv.data(), n, mask, ob.data(), dk1.data(), dv1.data());
    ASSERT_EQ(dk, dk1); ASSERT_EQ(dv, dv1); ASSERT_EQ(oa, ob); oa = ob = o; std::fill(dk.begin(), dk.end(), 9); dk1 = dk;
    K.scatter_keys(k.data(), n, mask, oa.data(), dk.data()); ref::scatter_keys(k.data(), n, mask, ob.data(), dk1.data());
    ASSERT_EQ(dk, dk1); ASSERT_EQ(oa, ob);
    oa = o;
    ASSERT_TRUE(preserves(K.scatter_pack, k.data(), v.data(), n, mask, oa.data(), d.data())); oa = o;
    ASSERT_TRUE(preserves(K.scatter_kv, kv.data(), n, mask, oa.data(), d.data(), 0)); oa = o;
    ASSERT_TRUE(preserves(K.scatter_unpack, kv.data(), n, mask, oa.data(), dk.data(), dv.data())); oa = o;
    ASSERT_TRUE(preserves(K.scatter_keys, k.data(), n, mask, oa.data(), dk.data(), 0));
  }
}

template <class T, int N> void test_smm(gwa_smm_fn f, Rng& rng) {
  ASSERT_TRUE(f);
  for (int round = 0; round < 120; round++) {
    const int64_t cnt = round < 40 ? round : rng.below(60), el = cnt * N * N, off = rng.below(17);
    std::vector<T> a(el + 1), b(el + 1), c(el + 40, T(5)), want = c;
    for (auto& x : a) x = rng.real<T>(round & 1);
    for (auto& x : b) x = rng.real<T>(round & 1);
    if (round % 5 == 0) std::fill(a.begin(), a.end(), T(-0.0));
    f(a.data(), b.data(), c.data() + off, cnt);
    ref::smm<T, N>(a.data(), b.data(), want.data() + off, cnt);
    ASSERT_TRUE(same(c, want)) << N << " x " << N << ", count " << cnt;
    ASSERT_TRUE(preserves(f, a.data(), b.data(), c.data() + off, cnt, 0, 0));
  }
}
TEST_P(AsmKern, SmallProducts) {
  if (!K.smm_f32[4]) GTEST_SKIP() << "no AVX-512";
  test_smm<float, 2>(K.smm_f32[2], rng); test_smm<float, 3>(K.smm_f32[3], rng); test_smm<float, 4>(K.smm_f32[4], rng); test_smm<float, 6>(K.smm_f32[6], rng);
  test_smm<float, 8>(K.smm_f32[8], rng); test_smm<float, 12>(K.smm_f32[12], rng); test_smm<float, 16>(K.smm_f32[16], rng);
  test_smm<double, 3>(K.smm_f64[3], rng); test_smm<double, 4>(K.smm_f64[4], rng); test_smm<double, 6>(K.smm_f64[6], rng); test_smm<double, 8>(K.smm_f64[8], rng);
}

TEST_P(AsmKern, ElementaryFunctions) {
  if (!K.exp_f32) GTEST_SKIP() << "no AVX-512";
  struct F { gwa_map_fn f; float (*ref)(float); const char* name; };
  for (const F& q : {F{K.exp_f32, ref::exp1, "exp"}, F{K.log_f32, ref::log1, "log"}, F{K.sin_f32, ref::sin1, "sin"}})
    for (int round = 0; round < 400; round++) {
      const int64_t n = round < 140 ? round : rng.below(5000), off = rng.below(17);
      std::vector<float> x(n + 32), y(n + 32, 5.f), want = y;
      bool big = false;
      for (int64_t i = 0; i < n; i++) {
        const uint32_t bits = uint32_t(rng.u());         // every bit pattern, or a moderate number
        memcpy(&x[off % 7 + i], &bits, 4);
        if (round & 1) x[off % 7 + i] = rng.real<float>(false) * 60;
        const float v = x[off % 7 + i];
        const bool slow = q.f == K.sin_f32 && fabsf(v) > 0x1p17f;
        big |= slow;
        want[off % 5 + i] = slow ? NAN : q.ref(v);
      }
      EXPECT_EQ(q.f(x.data() + off % 7, y.data() + off % 5, n) != 0, big);
      for (int64_t i = 0; i < n; i++) if (want[off % 5 + i] != want[off % 5 + i] && q.f == K.sin_f32 && fabsf(x[off % 7 + i]) > 0x1p17f) y[off % 5 + i] = NAN;
      ASSERT_TRUE(same(y, want)) << q.name << ", n " << n;
      ASSERT_TRUE(preserves(q.f, x.data(), y.data(), n, 0, 0, 0));
    }
}

TEST(RadixPairs, SortsStably) {
  if (!kernels().scatter_pack) GTEST_SKIP() << "no AVX-512";
  Rng rng;
  int sorted = 0;
  for (int round = 0; round < 400; round++) {
    const size_t n = size_t(1 + rng.below(round % 8 ? 3000 : 70000));
    const int bits = int(1 + rng.below(32)), lo = int(rng.below(33 - bits));
    const bool reverse = rng.below(2), in_b = rng.below(2);
    const uint32_t variable = round % 3 ? ~0u : uint32_t(rng.u() & rng.u() & rng.u());   // few variable bits: constant digits, many ties
    const uint32_t fixed = uint32_t(rng.u()) & ~variable, mask = (bits == 32 ? ~0u : (1u << bits) - 1);
    std::vector<uint32_t> ak(n + 2, 7), av(n + 2, 7), bk(n + 2, 7), bv(n + 2, 7);
    std::vector<char> scratch(radix_pairs_scratch(n));
    for (size_t i = 1; i <= n; i++) ak[i] = (uint32_t(rng.u()) & variable) | fixed, av[i] = uint32_t(i);
    const std::vector<uint32_t> k = ak, v = av;
    std::vector<uint32_t> order(n);
    std::iota(order.begin(), order.end(), 1);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) { const uint32_t p = k[x] >> lo & mask, q = k[y] >> lo & mask; return reverse ? p > q : p < q; });
    if (!radix_pairs(&ak[1], &av[1], &bk[1], &bv[1], n, lo, bits, reverse, in_b, scratch.data())) { ASSERT_TRUE(ak == k && av == v); continue; }
    sorted++;
    const auto &rk = in_b ? bk : ak, &rv = in_b ? bv : av;
    for (size_t i = 0; i < n; i++) ASSERT_TRUE(rk[i + 1] == k[order[i]] && rv[i + 1] == order[i]) << "element " << i << " of " << n << ", bits " << lo << " + " << bits;
    for (const auto* x : {&ak, &av, &bk, &bv}) ASSERT_TRUE((*x)[0] == 7 && (*x)[n + 1] == 7);
  }
  EXPECT_GT(sorted, 100);
}

TEST(GemmI8x6, MatchesReference) {
  if (!kernels().gemm_i8x6) GTEST_SKIP() << "no AMX";
  struct alignas(64) { uint8_t palette = 1, start = 0, zero[14] = {}; uint16_t bytes[16] = {}; uint8_t rows[16] = {}; } config;
  for (int t = 0; t < 8; t++) config.bytes[t] = 64, config.rows[t] = 16;
  asm volatile("ldtilecfg %0" : : "m"(config));
  Rng rng;
  struct Buffers { alignas(64) int8_t a[4 * 6144], b[4 * 3072]; alignas(64) int32_t tiles[6 * 256 + 16]; alignas(64) double out[33 * 16]; double rows[32], cols[16]; };
  auto x = std::make_unique<Buffers>(), y = std::make_unique<Buffers>();
  for (int round = 0; round < 60; round++) {
    for (auto& v : x->a) v = round % 5 ? int8_t(rng.u()) : int8_t(-128);   // the largest sums, too
    for (auto& v : x->b) v = round % 5 ? int8_t(rng.u()) : int8_t(-128);
    if (round % 4 == 0) for (auto& v : x->tiles) v = 77;
    for (auto& v : x->out) v = rng.real<double>(false);
    for (auto& v : x->rows) v = rng.real<double>(false);
    for (auto& v : x->cols) v = rng.real<double>(false);
    *y = *x;
    const auto call = [&](Buffers& q) {
      return gwa_i8x6_call{round % 7 == 6 ? nullptr : q.a, q.b, q.tiles, round % 7 == 5 ? nullptr : q.out, q.rows, q.cols, round % 3 == 0, (const char*)q.b, (const char*)q.a, rng.below(20), rng.below(49)};
    };
    const gwa_i8x6_call cx = call(*x), cy = call(*y);
    kernels().gemm_i8x6(&cx);
    ref::i8x6(cy);
    ASSERT_EQ(memcmp(x->tiles, y->tiles, sizeof x->tiles), 0) << "round " << round;
    ASSERT_EQ(memcmp(x->out, y->out, sizeof x->out), 0) << "round " << round;
  }
  asm volatile("tilerelease");
}

INSTANTIATE_TEST_SUITE_P(Both, AsmKern, ::testing::Values(Case{"assembly", assembled}, Case{"intrinsics", compiled}), [](const auto& i) { return i.param.name; });
}  // namespace
