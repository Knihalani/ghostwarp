// Transforms against an independent recursive DFT in higher precision, for every type, layout and algorithm. Arrays end at an unmapped page.
#include "base/cpu.h"
#include "fft/fft.h"

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <cmath>
#include <complex>
#include <cstring>
#include <random>
#include <vector>

#include "fft/kernels.h"

namespace {

using gw::fft::Type;
using LC = std::complex<long double>;

// ---- oracle: decimation in time on the smallest factor, O(n * sum of factors), twiddles from cosl/sinl
void oracle_rec(const LC* x, LC* y, int64_t n, int64_t s, const LC* w, int64_t ws) {  // w[j * ws] = exp(sign 2 pi i j / n)
  if (n == 1) { y[0] = x[0]; return; }
  int64_t p = 2;
  while (n % p) p++;
  const int64_t m = n / p;
  std::vector<LC> t(static_cast<size_t>(n));
  for (int64_t j = 0; j < p; j++) oracle_rec(x + j * s, &t[size_t(j * m)], m, s * p, w, ws * p);
  for (int64_t k = 0; k < n; k++) {
    LC a = 0;
    for (int64_t j = 0; j < p; j++) a += t[size_t(j * m + k % m)] * w[j * k % n * ws];
    y[k] = a;
  }
}
std::vector<LC> oracle_nd(std::vector<LC> x, const std::vector<int64_t>& n, int sign) {
  int64_t total = 1;
  for (int64_t v : n) total *= v;
  int64_t s = 1;
  for (size_t a = n.size(); a-- > 0;) {
    std::vector<LC> in(static_cast<size_t>(n[a])), out(static_cast<size_t>(n[a])), w(static_cast<size_t>(n[a]));
    for (int64_t j = 0; j < n[a]; j++) { const long double z = 2 * M_PIl * (long double)j / (long double)n[a]; w[size_t(j)] = LC(cosl(z), sign * sinl(z)); }
    for (int64_t i = 0; i < total; i++) {
      if (i / s % n[a]) continue;
      for (int64_t j = 0; j < n[a]; j++) in[size_t(j)] = x[size_t(i + j * s)];
      oracle_rec(in.data(), out.data(), n[a], 1, w.data(), 1);
      for (int64_t j = 0; j < n[a]; j++) x[size_t(i + j * s)] = out[size_t(j)];
    }
    s *= n[a];
  }
  return x;
}

// Memory that ends exactly at an unmapped page, 64-byte aligned start not guaranteed (as for user arrays).
struct Guarded {
  uint8_t *map, *p;
  size_t len;
  explicit Guarded(size_t bytes) {
    len = ((bytes + 4095) & ~size_t(4095)) + 4096;
    map = static_cast<uint8_t*>(mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    mprotect(map + len - 4096, 4096, PROT_NONE);
    p = map + len - 4096 - bytes;
    memset(map, 0x7B, size_t(p - map));
  }
  ~Guarded() { munmap(map, len); }
  bool front_intact() const { for (uint8_t* q = map; q < p; q++) if (*q != 0x7B) return false; return true; }
};

struct Case {
  Type type = Type::C2C;
  std::vector<int64_t> n;
  int64_t batch = 1, istride = 1, ostride = 1, igap = 0, ogap = 0;  // gap: distance beyond the packed one
  bool interleaved_batch = false;                       // stride = batch, dist = 1
  bool in_place = false;
  uint32_t flags = 0;
};

std::string show(const Case& c) {
  std::string s = "type " + std::to_string(int(c.type)) + " n";
  for (int64_t v : c.n) s += " " + std::to_string(v);
  return s + " batch " + std::to_string(c.batch) + " stride " + std::to_string(c.istride) + "/" + std::to_string(c.ostride) + (c.interleaved_batch ? " interleaved batch" : "") +
         (c.in_place ? " in place" : "") + " flags " + std::to_string(c.flags);
}

template <class T> double run_case(const Case& c, bool inverse) {
  const bool r2c = c.type == Type::R2C || c.type == Type::D2Z, c2r = c.type == Type::C2R || c.type == Type::Z2D;
  const size_t rank = c.n.size();
  std::vector<int64_t> ni = c.n, no = c.n;
  if (r2c) no[rank - 1] = c.n[rank - 1] / 2 + 1;
  if (c2r) ni[rank - 1] = c.n[rank - 1] / 2 + 1;
  if (c.in_place && r2c) ni[rank - 1] = 2 * no[rank - 1];
  if (c.in_place && c2r) no[rank - 1] = 2 * ni[rank - 1];
  int64_t is = c.interleaved_batch ? c.batch : c.istride, os = c.interleaved_batch ? c.batch : c.ostride;
  int64_t ti = is, to = os, total = 1, half_total = 1;
  for (size_t a = 0; a < rank; a++) { ti *= ni[a]; to *= no[a]; total *= c.n[a]; half_total *= a == rank - 1 ? c.n[a] / 2 + 1 : c.n[a]; }
  const int64_t id = c.interleaved_batch ? 1 : ti + c.igap, od = c.interleaved_batch ? 1 : to + c.ogap;
  const int iw = r2c ? 1 : 2, ow = c2r ? 1 : 2;
  auto last_index = [&](const std::vector<int64_t>& ext, const std::vector<int64_t>& used, int64_t s, int64_t d) {
    int64_t at = (c.batch - 1) * d, w = s;
    for (size_t a = rank; a-- > 0;) { at += (used[a] - 1) * w; w *= ext[a]; }
    return at + 1;
  };
  std::vector<int64_t> ui = c.n, uo = c.n;
  if (r2c) uo[rank - 1] = c.n[rank - 1] / 2 + 1;
  if (c2r) ui[rank - 1] = c.n[rank - 1] / 2 + 1;
  const size_t in_len = size_t(last_index(ni, ui, is, id) * iw), out_len = size_t(last_index(no, uo, os, od) * ow);
  Guarded gi(std::max(in_len, c.in_place ? out_len : 0) * sizeof(T)), go(out_len * sizeof(T));
  T *in = reinterpret_cast<T*>(gi.p), *out = c.in_place ? in : reinterpret_cast<T*>(go.p);
  std::mt19937_64 rng(uint64_t(total * 31 + c.batch));
  std::uniform_real_distribution<double> u(-1, 1);
  for (size_t i = 0; i < in_len; i++) in[i] = T(u(rng));
  if (!c.in_place) for (size_t i = 0; i < out_len; i++) out[i] = T(77);

  // Address of logical index i (row-major over `used`) of batch b.
  auto addr = [&](const std::vector<int64_t>& ext, const std::vector<int64_t>& used, int64_t s, int64_t d, int64_t b, int64_t i) {
    int64_t at = b * d, w = s;
    for (size_t a = rank; a-- > 0;) { at += i % used[a] * w; i /= used[a]; w *= ext[a]; }
    return at;
  };
  std::vector<std::vector<LC>> want;
  for (int64_t b = 0; b < c.batch; b++) {
    std::vector<LC> x(static_cast<size_t>(total));
    if (c2r) {                                          // make a consistent half spectrum from random real data
      for (LC& v : x) v = LC(u(rng), 0);
      std::vector<LC> X = oracle_nd(x, c.n, -1);
      for (int64_t i = 0; i < half_total; i++) {
        int64_t full = i / ui[rank - 1] * c.n[rank - 1] + i % ui[rank - 1], at = addr(ni, ui, is, id, b, i);
        in[2 * at] = T(X[size_t(full)].real()); in[2 * at + 1] = T(X[size_t(full)].imag());
      }
      for (LC& v : x) v *= (long double)total;
      want.push_back(x);
    } else {
      for (int64_t i = 0; i < total; i++) { int64_t at = addr(ni, ui, is, id, b, i); x[size_t(i)] = r2c ? LC(in[at], 0) : LC(in[2 * at], in[2 * at + 1]); }
      want.push_back(oracle_nd(x, c.n, inverse ? 1 : -1));
    }
  }
  std::vector<T> keep(in, in + in_len);
  gw::fft::Plan* p = nullptr;
  gwResult r = gw::fft::plan_many(&p, uint32_t(rank), c.n.data(), ni.data(), is, id, no.data(), os, od, c.type, c.batch, c.flags, true);
  EXPECT_EQ(r, GW_OK) << show(c);
  if (r != GW_OK) return 1;
  EXPECT_EQ(gw::fft::exec(p, in, out, inverse), GW_OK) << show(c);
  SCOPED_TRACE(show(c) + " | " + gw::fft::describe(p));
  if (!c.in_place) { EXPECT_EQ(memcmp(keep.data(), in, in_len * sizeof(T)), 0) << "input changed"; EXPECT_TRUE(go.front_intact()); }
  EXPECT_TRUE(gi.front_intact());
  long double e = 0, q = 0;
  std::vector<char> seen(out_len);
  for (int64_t b = 0; b < c.batch; b++)
    for (int64_t i = 0; i < (r2c ? half_total : total); i++) {
      const int64_t full = r2c ? i / uo[rank - 1] * c.n[rank - 1] + i % uo[rank - 1] : i, at = addr(no, uo, os, od, b, i);
      const LC g = c2r ? LC(out[at], 0) : LC(out[2 * at], out[2 * at + 1]), w = want[size_t(b)][size_t(full)];
      for (int k = 0; k < ow; k++) seen[size_t(at * ow + k)] = 1;
      e += std::norm(g - w); q += std::norm(w);
    }
  if (!c.in_place) for (size_t i = 0; i < out_len; i++) if (!seen[i]) EXPECT_EQ(out[i], T(77)) << "gap overwritten at " << i;
  gw::fft::destroy(p);
  const double err = double(sqrtl(e / q)), lg = std::max(1.0, std::log2(double(total)));
  bool prime = false;
  for (int64_t v : c.n) prime |= !gw::fft::smooth(v);
  const double eps = sizeof(T) == 8 ? 0x1p-53 : 0x1p-24, bound = eps * (prime ? 6 : 1.5) * std::sqrt(lg) + eps;
  EXPECT_LT(err, bound) << show(c);
  return err / eps;
}
void check(Case c) {
  if (uint8_t(c.type) < 3) run_case<float>(c, false); else run_case<double>(c, false);
  if (c.type == Type::C2C) run_case<float>(c, true);
  if (c.type == Type::Z2Z) run_case<double>(c, true);
}
const Type kAll[] = {Type::C2C, Type::R2C, Type::C2R, Type::Z2Z, Type::D2Z, Type::Z2D};

TEST(Fft, EveryLengthTo300) {
  for (Type t : kAll) for (int64_t n = 1; n <= 300; n++) { check({t, {n}}); if (HasFailure()) return; }
}
TEST(Fft, Lengths) {
  for (Type t : kAll) for (int64_t n : {343, 360, 512, 625, 729, 1000, 1001, 1024, 1536, 2048, 2310, 3125, 4096, 5040, 8192, 10007, 14641, 16384, 30030, 32768, 65536}) { check({t, {n}}); if (HasFailure()) return; }
}
TEST(Fft, Large) {
  for (Type t : {Type::C2C, Type::R2C, Type::C2R, Type::Z2Z, Type::D2Z, Type::Z2D}) for (int64_t n : {1 << 17, 3 << 16, 100000, 1 << 19}) { check({t, {n}}); if (HasFailure()) return; }
}
// Larger than the caches: slabs and tiles, against the direct way (which the tests of smaller arrays check).
template <class T> void compare_tiles(Type t, const std::vector<int64_t>& n, int64_t batch, bool in_place) {
  const bool r2c = t == Type::R2C || t == Type::D2Z;
  gw::fft::Plan *a = nullptr, *b = nullptr;
  ASSERT_EQ(gw::fft::plan_many(&a, uint32_t(n.size()), n.data(), nullptr, 1, 0, nullptr, 1, 0, t, batch), GW_OK);
  ASSERT_EQ(gw::fft::plan_many(&b, uint32_t(n.size()), n.data(), nullptr, 1, 0, nullptr, 1, 0, t, batch, gw::fft::kNoTiles), GW_OK);
  EXPECT_NE(std::string(gw::fft::describe(a)).find("tiles"), std::string::npos) << gw::fft::describe(a);
  size_t in_bytes, out_bytes;
  gw::fft::span_bytes(a, in_place, &in_bytes, &out_bytes);
  for (bool inverse : {false, true}) {
    if (r2c && inverse) break;
    Guarded in(std::max(in_bytes, in_place ? out_bytes : 0)), out(out_bytes), want(out_bytes);
    std::mt19937_64 g(5);
    std::uniform_real_distribution<double> u(-1, 1);
    for (size_t i = 0; i < in_bytes / sizeof(T); i++) reinterpret_cast<T*>(in.p)[i] = T(u(g));
    ASSERT_EQ(gw::fft::exec(b, in.p, want.p, inverse), GW_OK);
    if (in_place && r2c) {                              // the padded layout: move the rows apart
      const int64_t row = n.back(), wide = 2 * (row / 2 + 1);
      for (int64_t j = (int64_t(in_bytes / sizeof(T)) + wide - 1) / wide; j-- > 0;) memmove(reinterpret_cast<T*>(in.p) + j * wide, reinterpret_cast<T*>(in.p) + j * row, size_t(row) * sizeof(T));
    }
    ASSERT_EQ(gw::fft::exec(a, in.p, in_place ? in.p : out.p, inverse), GW_OK);
    const T *x = reinterpret_cast<const T*>(in_place ? in.p : out.p), *y = reinterpret_cast<const T*>(want.p);
    double e = 0, q = 0;
    for (size_t i = 0; i < out_bytes / sizeof(T); i++) { e += (double(x[i]) - y[i]) * (double(x[i]) - y[i]); q += double(y[i]) * y[i]; }
    EXPECT_LT(std::sqrt(e / q), sizeof(T) == 8 ? 1e-15 : 5e-7) << gw::fft::describe(a) << (in_place ? " in place" : "") << (inverse ? " inverse" : "");
  }
  gw::fft::destroy(a); gw::fft::destroy(b);
}
TEST(Fft, LargeTwoAndThreeDimensions) {
  if (gw::isa() < gw::Isa::Avx512Base) GTEST_SKIP();
  for (bool in_place : {false, true}) {
    for (const std::vector<int64_t>& n : std::vector<std::vector<int64_t>>{{1024, 1100}, {2048, 1024}, {120, 96, 110}, {128, 128, 128}}) {
      for (Type t : {Type::C2C, Type::R2C}) compare_tiles<float>(t, n, 1, in_place);
      for (Type t : {Type::Z2Z, Type::D2Z}) compare_tiles<double>(t, n, 2, in_place);
      if (HasFailure()) return;
    }
  }
}
TEST(Fft, Batches) {
  for (Type t : kAll) for (int64_t n : {8, 15, 64, 100, 256, 1000}) {
    check({t, {n}, 7}); check({t, {n}, 40});
    check({t, {n}, 5, 1, 1, 3, 9});
    check({t, {n}, 3, 2, 3, 1, 2});
    for (int64_t b : {1, 5, 16, 35}) check({t, {n}, b, 1, 1, 0, 0, true});
    if (HasFailure()) return;
  }
}
// At least a vector of short transforms: one codelet for all of them, whole groups and a remainder.
TEST(Fft, Stacks) {
  for (Type t : kAll) for (int64_t n = 2; n <= 66; n++) {
    check({t, {n}, 16}); check({t, {n}, 43, 1, 1, 3, 5}); check({t, {n}, 21, 1, 1, 0, 0, false, true});
    if (HasFailure()) return;
  }
  for (Type t : {Type::C2C, Type::Z2Z}) for (int64_t n = 67; n <= 260; n++) { if (n % 2 && n % 9) continue; check({t, {n}, 16}); check({t, {n}, 37, 1, 1, 3, 5}); check({t, {n}, 19, 1, 1, 0, 0, false, true}); if (HasFailure()) return; }
  for (Type t : {Type::R2C, Type::C2R, Type::D2Z, Type::Z2D}) for (int64_t n : {68, 90, 99, 100, 128, 130, 144, 200, 256, 300, 512}) { check({t, {n}, 16}); check({t, {n}, 37, 1, 1, 3, 5}); check({t, {n}, 19, 1, 1, 0, 0, false, true}); if (HasFailure()) return; }
  for (Type t : kAll) check({t, {3, 20, 12}, 2});
}
TEST(Fft, InPlace) {
  for (Type t : kAll) for (int64_t n : {1, 2, 7, 16, 30, 64, 360, 1024, 97, 4096, 1 << 17}) { check({t, {n}, n > 5000 ? 1 : 3, 1, 1, 0, 0, false, true}); if (HasFailure()) return; }
  for (Type t : {Type::C2C, Type::Z2Z}) for (int64_t n : {5, 64, 100}) check({t, {n}, 20, 1, 1, 0, 0, true, true});
  for (Type t : kAll) { check({t, {32, 48}, 2, 1, 1, 0, 0, false, true}); check({t, {8, 12, 18}, 2, 1, 1, 0, 0, false, true}); }
}
TEST(Fft, TwoAndThreeDimensions) {
  for (Type t : kAll) {
    for (std::vector<int64_t> n : std::vector<std::vector<int64_t>>{{1, 1}, {2, 3}, {16, 16}, {5, 64}, {64, 5}, {37, 20}, {100, 60}, {128, 256}, {4, 4, 4}, {3, 5, 7}, {16, 32, 64}, {32, 1, 9}, {20, 30, 41}}) {
      check({t, n}); check({t, n, 3}); check({t, n, 2, 2, 3, 5, 1});
      if (HasFailure()) return;
    }
  }
}
TEST(Fft, Portable) {
  for (Type t : kAll) { for (int64_t n : {1, 2, 3, 12, 30, 64, 97, 1000}) check({t, {n}, 2, 1, 1, 0, 0, false, false, gw::fft::kPortable}); check({t, {6, 10, 8}, 2, 1, 1, 0, 0, false, false, gw::fft::kPortable}); }
}
TEST(Fft, RejectsNonsense) {
  gw::fft::Plan* p = nullptr;
  const int64_t n[3] = {8, 0, 8}, m[1] = {8};
  EXPECT_EQ(gw::fft::plan_many(&p, 3, n, nullptr, 1, 0, nullptr, 1, 0, Type::C2C, 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gw::fft::plan_many(&p, 1, m, nullptr, 1, 0, nullptr, 1, 0, Type::C2C, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gw::fft::plan_many(&p, 4, n, nullptr, 1, 0, nullptr, 1, 0, Type::C2C, 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(p, nullptr);
  EXPECT_EQ(gw::fft::exec(nullptr, n, nullptr, false), GW_ERROR_INVALID_VALUE);
}

}  // namespace
