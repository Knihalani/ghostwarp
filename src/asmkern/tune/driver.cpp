// driver.cpp - measures and checks candidate kernels.
//   driver <lib.so> <family> <rounds> <symbol>...     prints:  <symbol> <cycles per call> <ns per call> <core GHz> <ok|BAD>   and first "units <n>"
// Candidates run in turn within every round, so slow drifts of the machine hit all of them alike.
#include <dlfcn.h>
#include <functional>
#include <map>
#include <string>
#include "../kernel_abi.h"
#include "../reference.h"
#include "lab.h"
using namespace lab;

struct Family {
  virtual ~Family() = default;
  double units = 1;                                     // work items per call, for the report
  virtual void call(void* fn) = 0;                      // timed
  virtual void reset() {}                               // before every check
  virtual bool check(void* fn) = 0;                     // compares with the reference
};

template <class T> struct Gemm : Family {
  static constexpr int W = 64 / sizeof(T), NR = 2 * W; long kc; T *a, *b, *c, *c1; const long ldc = 14 * W * 3;
  explicit Gemm(long kc) : kc(kc) { char* m = huge(1 << 20); Rng r; a = (T*)(m + 0x80); b = (T*)(m + 0x40000 + 0x4c0); c = (T*)(m + 0x80000 + 0x980); c1 = (T*)(m + 0xc0000 + 0x980);
    for (long i = 0; i < kc * 14; i++) a[i] = r.f(); for (long i = 0; i < kc * NR; i++) b[i] = r.f(); units = double(kc); reset(); }
  void reset() override { Rng r; for (long i = 0; i < 14 * ldc; i++) c[i] = c1[i] = r.f(); }
  void call(void* f) override { ((gwa_gemm_fn)f)(kc, a, b, c, ldc * sizeof(T), b); }
  bool check(void* f) override { bool ok = true; for (long k : {kc, 1L, 2L, 3L, 4L, 5L, 7L, 0L}) { reset(); ((gwa_gemm_fn)f)(k, a, b, c, ldc * sizeof(T), b); gw::asmkern::ref::gemm<T>(k, a, b, c1, ldc * sizeof(T)); ok &= !memcmp(c, c1, 14 * ldc * sizeof(T)); } return ok; }
};

struct StarBench : Family {
  static constexpr int n = 64, st = 72 * 16; int kind; float *wb, *ub, *in, *out; float coef[4] = {0.2f, -4.f, 0.25f, 0}; alignas(64) int idx[16]; float* save; size_t bytes; int j = 0;
  explicit StarBench(int kind) : kind(kind) { char* m = huge(1 << 20); wb = (float*)m; ub = wb + 4 * st + 80; in = ub + 3 * st + 16 * 9; out = in + 1024; bytes = (char*)(out + 1024) - m; save = (float*)(m + (1 << 19)); units = n; for (int i = 0; i < 16; i++) idx[i] = i < 15 ? i + 1 : 16; reset(); }
  void reset() override { Rng r; for (size_t i = 0; i < bytes / 4; i++) wb[i] = 1 + r.f(); j = 0; }
  gwa_star_row row() { auto W = [&](int j) { return wb + (j & 3) * st + 32; }; auto U = [&](int j) { return ub + ((j + 300) % 3) * st + 32; };
    gwa_star_row p{W(j), W(j + 1), W(j + 2), U(j), U(j + 1), U(j + 2), W(j + 3) + 16, in + (j & 1) * 128, out + (j & 7) * 128, idx, coef}; j = (j + 1) % 12000; return p; }
  void call(void* f) override { for (int q = 0; q < 8; q++) { gwa_star_row p = row(); ((gwa_star_fn)f)(&p, n); } }
  bool check(void* f) override { for (int len : {n, 1, 2, 3, 5, 66, 68}) { reset(); auto run = [&](auto&& g) { for (int q = 0; q < 24; q++) { gwa_star_row p = row(); g(&p, (int64_t)len); } }; run((gwa_star_fn)f); memcpy(save, wb, bytes); reset(); run([&](const gwa_star_row* p, int64_t n) { gw::asmkern::ref::star(kind, p, n); }); if (memcmp(save, wb, bytes)) return false; } return true; }
};

struct LifeBench : Family {
  static constexpr int th = 64, nr = 69; uint64_t *wb, *ub, *in, *out; alignas(64) uint64_t idx[8]; char* save; size_t bytes; int j = 0;
  LifeBench() { char* m = huge(1 << 20); wb = (uint64_t*)m; ub = wb + (4 * nr + 7) * 8; in = ub + (3 * nr + 3) * 8; out = in + 256; bytes = (char*)(out + 256) - m; save = m + (1 << 19); for (int i = 0; i < 8; i++) idx[i] = i < 7 ? i + 1 : 8; units = th * 2; reset(); }
  void reset() override { Rng r; for (size_t i = 0; i < bytes / 4; i++) ((uint32_t*)wb)[i] = r.u(); j = 0; }
  gwa_life_col col() { auto W = [&](int j) { return wb + (j & 3) * nr * 8 + 16; }; auto U = [&](int j) { return ub + ((j + 300) % 3) * nr * 8 + 16; };
    gwa_life_col p{W(j), W(j + 1), W(j + 2), U(j), U(j + 1), U(j + 2), W(j + 3) + 8, in, 1, out, 1, idx}; j = (j + 1) % 12000; return p; }
  void call(void* f) override { for (int q = 0; q < 4; q++) { gwa_life_col p = col(); ((gwa_life_fn)f)(&p, th); } }
  bool check(void* f) override { for (int len : {th, 2, 4, 6, 8, 10}) { reset(); auto run = [&](auto&& g) { for (int q = 0; q < 12; q++) { gwa_life_col p = col(); g(&p, (int64_t)len); } }; run((gwa_life_fn)f); memcpy(save, wb, bytes); reset(); run([&](const gwa_life_col* p, int64_t n) { gw::asmkern::ref::life_b3s23(p, n); }); if (memcmp(save, wb, bytes)) return false; } return true; }
};

// Every element goes from an L2-sized bucket to a second one, as in the bucket sorts of the engine. mode: 0 pack, 1 kv, 2 unpack, 3 keys.
struct ScatterBench : Family {
  long n; int mode; uint32_t *k, *v, *d, *d1; uint32_t o0[256], o[256]; uint64_t mask = 0xff00;
  ScatterBench(long n, int mode) : n(n), mode(mode) { char* m = huge(8 * n * 8 + 65536); auto at = [&](int q) { return (uint32_t*)(m + q * (n * 8 + 4096 + 64 * 5)); }; k = at(0); v = at(1); d = at(2); d1 = at(4); units = double(n); fill(0); }
  void fill(int kind) { Rng r; memset(o0, 0, sizeof o0); for (long i = 0; i < 2 * n; i++) { k[i] = kind == 1 ? r.u() & 0xffff00ff : kind == 2 ? (r.u() & 3) << 8 : r.u(); if (i < n) v[i] = r.u(); } for (long i = 0; i < n; i++) o0[(k[mode == 1 || mode == 2 ? 2 * i : i] >> 8) & 255]++; uint32_t s = 0; for (auto& x : o0) { uint32_t c = x; x = s; s += c; } }
  template <class A, class B, class C, class D> void go(uint32_t* o, uint32_t* d, A pack, B kv, C unpack, D keys) {
    if (mode == 0) pack(k, v, n, mask, o, (uint64_t*)d); else if (mode == 1) kv((const uint64_t*)k, n, mask, o, (uint64_t*)d); else if (mode == 2) unpack((const uint64_t*)k, n, mask, o, d, d + n + 80); else keys(k, n, mask, o, d); }
  void run(void* f) { go(o, d, (gwa_scatter_pack_fn)f, (gwa_scatter_kv_fn)f, (gwa_scatter_unpack_fn)f, (gwa_scatter_keys_fn)f); }
  void call(void* f) override { memcpy(o, o0, sizeof o); run(f); }
  bool check(void* f) override { namespace R = gw::asmkern::ref; const long full = n, bytes = (2 * n + 80) * 4; bool ok = true;
    for (int kind = 0; kind < 3; kind++) for (long len : {full, 0L, 1L, 2L, 3L, 7L, 33L, 100L}) { n = len; fill(kind); memset(d, 1, bytes); memset(d1, 1, bytes); memcpy(o, o0, sizeof o); run(f); uint32_t e[256]; memcpy(e, o0, sizeof e); go(e, d1, R::scatter_pack, R::scatter_kv, R::scatter_unpack, R::scatter_keys); ok &= !memcmp(d, d1, bytes) && !memcmp(o, e, sizeof e); }
    n = full; fill(0); return ok; }
};

template <class T, int N> struct Smm : Family {
  static constexpr long cnt = N <= 2 ? 512 : N <= 4 ? 128 : N <= 8 ? 32 : 8, el = cnt * N * N; T *a, *b, *c, *c1;
  Smm() { char* m = huge(1 << 19); a = (T*)m; b = (T*)(m + 0x10000 + 0x400); c = (T*)(m + 0x20000 + 0x800); c1 = (T*)(m + 0x30000); units = cnt; reset(); }
  void reset() override { Rng r; for (long i = 0; i < el; i++) { a[i] = r.f(); b[i] = r.f(); if (i % 7 == 0) a[i] = -0.f; } for (long i = 0; i < N * N && i < el; i++) a[i] = -0.f; }
  void call(void* f) override { ((gwa_smm_fn)f)(a, b, c, cnt); }
  bool check(void* f) override { bool ok = true; for (long len : {cnt, 0L, 1L, 2L, 3L, 4L, 5L, 7L}) for (long off : {0L, 1L}) { reset(); memset(c, 3, (el + 40) * sizeof(T)); memset(c1, 3, (el + 40) * sizeof(T)); const long l = std::min(len, cnt - 1 + (off == 0)); ((gwa_smm_fn)f)(a + off, b + off, c + off, l); gw::asmkern::ref::smm<T, N>(a + off, b + off, c1 + off, l); ok &= !memcmp(c, c1, (el + 40) * sizeof(T)); } return ok; }
};

struct MapBench : Family {                                // 8 KB in, 8 KB out: first-level cache
  static constexpr long n = 2048; float *x, *y, *y1; int fn;
  explicit MapBench(int fn) : fn(fn) { char* m = huge(1 << 16); x = (float*)m; y = (float*)(m + 0x3000 + 0x240); y1 = (float*)(m + 0x8000); units = n; reset(); }
  void reset() override { Rng r; for (long i = 0; i < n; i++) x[i] = fn == 1 ? 1.5f + 1.4f * r.f() + (i & 7) * 100 : 20 * r.f(); }
  void call(void* f) override { ((gwa_map_fn)f)(x, y, n); }
  bool check(void* f) override { namespace R = gw::asmkern::ref; bool ok = true; for (long len : {n, 0L, 1L, 15L, 16L, 17L, 63L, 65L, 130L}) { reset(); memset(y, 1, n * 4); memset(y1, 1, n * 4); ((gwa_map_fn)f)(x, y, len); for (long i = 0; i < len; i++) y1[i] = fn == 0 ? R::exp1(x[i]) : fn == 1 ? R::log1(x[i]) : R::sin1(x[i]); ok &= !memcmp(y, y1, n * 4); } return ok; }
};

static Family* make(const std::string& f) {
  if (f == "sgemm") return new Gemm<float>(192);
  if (f == "sgemm_l2") return new Gemm<float>(384);
  if (f == "dgemm") return new Gemm<double>(192);
  if (f == "jacobi") return new StarBench(0);
  if (f == "heat5") return new StarBench(1);
  if (f == "life") return new LifeBench;
  const char* modes[] = {"scatter_pack", "scatter_kv", "scatter_unpack", "scatter_keys"};
  for (int i = 0; i < 4; i++) if (f == modes[i]) return new ScatterBench(16384, i);
  if (f == "exp") return new MapBench(0);
  if (f == "log") return new MapBench(1);
  if (f == "sin") return new MapBench(2);
  if (f == "smm2") return new Smm<float, 2>;
  if (f == "smm3") return new Smm<float, 3>;
  if (f == "smm4") return new Smm<float, 4>;
  if (f == "smm6") return new Smm<float, 6>;
  if (f == "smm8") return new Smm<float, 8>;
  if (f == "smm12") return new Smm<float, 12>;
  if (f == "smm16") return new Smm<float, 16>;
  if (f == "smm3d") return new Smm<double, 3>;
  if (f == "smm4d") return new Smm<double, 4>;
  if (f == "smm6d") return new Smm<double, 6>;
  if (f == "smm8d") return new Smm<double, 8>;
  return nullptr;
}

int main(int argc, char** argv) {
  if (argc < 5) { fprintf(stderr, "usage: driver lib.so family rounds symbol...\n"); return 2; }
  void* h = dlopen(argv[1], RTLD_NOW); if (!h) { fprintf(stderr, "%s\n", dlerror()); return 2; }
  if (getenv("GWA_CPU")) pin(atoi(getenv("GWA_CPU")));
  amx_on(); Family* F = make(argv[2]); if (!F) { fprintf(stderr, "unknown family %s\n", argv[2]); return 2; }
  const int rounds = atoi(argv[3]); std::vector<std::string> names(argv + 4, argv + argc); std::vector<void*> fn; std::vector<bool> ok; std::vector<Series> s(names.size());
  for (auto& n : names) { void* p = dlsym(h, n.c_str()); if (!p) { fprintf(stderr, "no symbol %s\n", n.c_str()); return 2; } fn.push_back(p); ok.push_back(F->check(p)); }
  F->reset();
  for (int r = 0; r < rounds; r++) for (size_t i = 0; i < fn.size(); i++) if (ok[i]) { F->call(fn[i]); sample(s[i], [&] { F->call(fn[i]); }); }
  printf("units %g\n", F->units);
  for (size_t i = 0; i < fn.size(); i++) { Sample q = s[i].low(); printf("%s %.2f %.2f %.3f %s\n", names[i].c_str(), q.cycles, q.ns, q.ghz, ok[i] ? "ok" : "BAD"); }
}
