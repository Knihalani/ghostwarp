// Every kind of generated kernel, with every plan and mode the tuner may choose, against the portable implementation in double precision; and the operation counts
// the generator is supposed to reach.
#include <gtest/gtest.h>
#include <unistd.h>
#include <sys/mman.h>

#include <complex>
#include <cstring>
#include <random>

#include "base/cpu.h"
#include "fft/line.h"
#include "fft/tune.h"

namespace gw::fft {
namespace {

using Cd = std::complex<double>;

// Memory that ends at an inaccessible page: reading or writing past the end of the data is a crash.
struct Guarded {
  uint8_t *map, *p;
  size_t bytes;
  explicit Guarded(size_t n, size_t align = 64) {
    bytes = ((n + 4095) & ~size_t(4095)) + 4096;
    map = static_cast<uint8_t*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    mprotect(map + bytes - 4096, 4096, PROT_NONE);
    p = map + ((bytes - 4096 - n) & ~(align - 1));
  }
  ~Guarded() { munmap(map, bytes); }
  Guarded(const Guarded&) = delete;
};

struct Reference {
  std::vector<Cd> in, out;
  Reference(int64_t n, bool inverse, uint64_t seed) : in(static_cast<size_t>(n)), out(static_cast<size_t>(n)) {
    std::mt19937_64 g(seed);
    std::uniform_real_distribution<double> u(-1, 1);
    for (Cd& c : in) c = {float(u(g)), float(u(g))};      // exact in both precisions
    auto l = make_portable_line(n, true, inverse);
    std::vector<uint8_t> s(l->scratch() + 64);
    l->run(reinterpret_cast<const uint8_t*>(in.data()), reinterpret_cast<uint8_t*>(out.data()), reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(s.data()) + 63) & ~uintptr_t(63)));
  }
};
void put(uint8_t* p, const std::vector<Cd>& v, bool dbl) {
  for (size_t i = 0; i < v.size(); i++) {
    if (dbl) { memcpy(p + 16 * i, &v[i], 16); continue; }
    const float x[2] = {float(v[i].real()), float(v[i].imag())};
    memcpy(p + 8 * i, x, 8);
  }
}
double error(const uint8_t* p, const std::vector<Cd>& want, bool dbl) {
  double e = 0, s = 0;
  for (size_t i = 0; i < want.size(); i++) {
    double d[2];
    if (dbl) memcpy(d, p + 16 * i, 16); else { float f[2]; memcpy(f, p + 8 * i, 8); d[0] = f[0]; d[1] = f[1]; }
    e += std::norm(Cd(d[0], d[1]) - want[i]); s += std::norm(want[i]);
  }
  return std::sqrt(e / s);
}
double limit(bool dbl) { return dbl ? 8e-16 : 4e-7; }
bool skip() { return isa() < Isa::Avx512Base; }

TEST(FftKernels, RowEveryPlanAndMode) {
  if (skip()) GTEST_SKIP();
  for (int64_t n : {2, 3, 7, 12, 16, 30, 48, 64, 90, 128, 210, 256, 343, 512, 720, 1000, 1024, 1536, 2048, 4096, 5040, 8192})
    for (bool inverse : {false, true}) {
      const Reference ref(n, inverse, uint64_t(n));
      for (bool dbl : {false, true})
        for (const auto& r : radix_plans(n, dbl, true, 6))
          for (int mode : {0, 3, 4, 7}) {
            if (mode && n < 512) continue;
            Blob b;
            RowOptions o;
            o.dbl = dbl; o.inverse = inverse; o.radices = r; o.prefetch = mode; o.nt = true;
            Row f(b, n, o);
            ASSERT_TRUE(b.commit());
            f.resolve(b);
            const size_t bytes = size_t(n) * (dbl ? 16 : 8);
            Guarded in(bytes), out(bytes), tmp(f.tmp_bytes() + 64), odd(bytes, dbl ? 16 : 8);
            put(in.p, ref.in, dbl); put(odd.p, ref.in, dbl);
            std::string what = std::to_string(n) + (dbl ? " f64" : " f32") + (inverse ? " inverse" : "") + " mode " + std::to_string(mode) + " radices";
            for (int x : r) what += " " + std::to_string(x);
            f.run(in.p, out.p, tmp.p);
            EXPECT_LT(error(out.p, ref.out, dbl), limit(dbl)) << what;
            f.run(in.p, out.p, tmp.p, true);
            EXPECT_LT(error(out.p, ref.out, dbl), limit(dbl)) << what << " streaming";
            f.run(odd.p, odd.p, tmp.p);
            EXPECT_LT(error(odd.p, ref.out, dbl), limit(dbl)) << what << " in place";
            if (HasFailure()) return;
          }
    }
}

TEST(FftKernels, InRegisters) {
  if (skip()) GTEST_SKIP();
  int sizes = 0;
  for (bool dbl : {false, true})
    for (int64_t n = 2; n <= 1024; n++) {
      if (!Stack::possible_short(n, dbl)) continue;
      sizes++;
      for (bool inverse : {false, true})
        for (int64_t gap : {0, 3})
          for (bool prefetch : {false, true}) {
            const Reference one(n, inverse, 1), two(n, inverse, 2), three(n, inverse, 3);
            const Reference* refs[3] = {&one, &two, &three};
            Blob b;
            StackOptions o;
            const int64_t cx = dbl ? 16 : 8, dist = (n + gap) * cx;
            o.dbl = dbl; o.inverse = inverse; o.how = Batch::Short; o.in_dist = o.out_dist = dist; o.prefetch = prefetch; o.nt = true;
            Stack f(b, n, o);
            Short single(b, n, dbl, inverse);
            ASSERT_TRUE(b.commit());
            f.resolve(b); single.resolve(b);
            const int64_t count = 3 * f.width();
            const size_t bytes = size_t(count * dist - gap * cx);
            Guarded in(bytes, size_t(cx)), out(bytes, size_t(cx));
            for (int64_t t = 0; t < count; t++) put(in.p + t * dist, refs[t % 3]->in, dbl);
            f.run(in.p, out.p, 3, nullptr);
            for (int64_t t = 0; t < count; t++) EXPECT_LT(error(out.p + t * dist, refs[t % 3]->out, dbl), limit(dbl)) << n << (dbl ? " f64 " : " f32 ") << t;
            if (f.can_stream()) {
              Guarded streamed(bytes);
              f.run(in.p, streamed.p, 3, nullptr, true);
              for (int64_t t = 0; t < count; t++) EXPECT_EQ(memcmp(streamed.p + t * dist, out.p + t * dist, size_t(n * cx)), 0) << n << " streaming differs";
            }
            f.run(in.p, in.p, 3, nullptr);
            EXPECT_EQ(memcmp(in.p, out.p, size_t(n * cx)), 0) << n << " in place differs";
            single.run(in.p, out.p);                    // what is in there now is as good an input as any
            put(in.p, one.in, dbl);
            single.run(in.p, in.p);
            EXPECT_LT(error(in.p, one.out, dbl), limit(dbl)) << n << " single";
            if (HasFailure()) return;
          }
    }
  EXPECT_EQ(sizes, 3 + 4);                              // 64 128 256; 16 32 64 128
}

TEST(FftKernels, BigEveryPlan) {
  if (skip()) GTEST_SKIP();
  for (int64_t n : {8192, 14400, 32768, 65536, 92160})
    for (bool inverse : {false, true}) {
      const Reference ref(n, inverse, uint64_t(n));
      for (bool dbl : {false, true})
        for (const BigChoice& c : big_plans(n, dbl, 5)) {
          Blob b;
          BigOptions o;
          o.dbl = dbl; o.inverse = inverse; o.a = c.a; o.b = c.b; o.nt_out = o.nt_tmp = n % 3 == 0;
          Big f(b, n, o);
          ASSERT_TRUE(b.commit());
          f.resolve(b);
          const size_t bytes = size_t(n) * (dbl ? 16 : 8);
          Guarded in(bytes), out(bytes), work(f.tmp_bytes() + f.buf_bytes() + 64);
          put(in.p, ref.in, dbl);
          f.run(in.p, out.p, work.p);
          EXPECT_LT(error(out.p, ref.out, dbl), limit(dbl)) << n << (dbl ? " f64 " : " f32 ") << c.a[0] << " .. | " << c.b[0] << " ..";
          if (HasFailure()) return;
        }
    }
}

// The counts of additions, multiplications and fused operations that make the plans fast. A change of the algebra must not raise them unnoticed.
TEST(FftKernels, OperationCounts) {
  const struct { int n, complex_ops, real_ops; } want[] = {{2, 4, 2}, {4, 16, 6}, {8, 52, 20}, {16, 144, 59}, {32, 372, 0}, {64, 912, 401}};
  for (const auto& w : want)
    for (int real : {0, 1}) {
      if (!Stack::possible(w.n, false, real ? Kind::RealToHalf : Kind::Complex)) continue;
      Blob b;
      StackOptions o;
      o.kind = real ? Kind::RealToHalf : Kind::Complex; o.in_dist = o.out_dist = 1024;
      Stack s(b, w.n, o);
      const int most = real ? w.real_ops : w.complex_ops;
      if (most) { EXPECT_LE(s.kerns()[0].stats.arith, most) << w.n << (real ? " real" : " complex"); }
    }
}

}  // namespace
}  // namespace gw::fft
