// lab.h - measuring a short function in core cycles on a noisy virtual machine without performance counters.
//
// Every sample is bracketed by a chain of dependent register additions, which takes one core cycle each whatever the clock does, so
// cycles = kernel ticks / chain ticks * chain length. The result is a low quantile over many samples: interruptions and cache pollution only add time.
// (The chain adds a register: Golden Cove executes `add reg, imm` at rename, several per cycle.)
#pragma once
#include <immintrin.h>
#include <x86intrin.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sched.h>
#include <unistd.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lab {
inline uint64_t tsc() { unsigned a; _mm_lfence(); uint64_t t = __rdtscp(&a); _mm_lfence(); return t; }
inline __attribute__((noinline)) void chain(long n) {   // n core cycles, n a multiple of 32
  asm volatile("1: .rept 32\n add %%rcx, %%rax\n .endr\n sub $32, %0\n jg 1b\n" : "+r"(n) : : "rax", "rcx", "cc");
}
inline void pin(int c) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(c, &s); sched_setaffinity(0, sizeof s, &s); }
inline char* huge(size_t b) {                            // zeroed, 2 MB aligned, transparent huge pages
  size_t r = (b + (4u << 20)) & ~size_t((2u << 20) - 1);
  char* p = (char*)mmap(nullptr, r + (2u << 20), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED) abort();
  p = (char*)(((uintptr_t)p + (2u << 20) - 1) & ~uintptr_t((2u << 20) - 1));
  madvise(p, r, MADV_HUGEPAGE); memset(p, 0, r); return p;
}
inline bool amx_on() {
  if (syscall(SYS_arch_prctl, 0x1023, 18)) return false;
  alignas(64) uint8_t c[64] = {1}; for (int i = 0; i < 8; i++) { c[16 + 2 * i] = 64; c[48 + i] = 16; }
  asm volatile("ldtilecfg %0" : : "m"(*(char(*)[64])c)); return true;
}
struct Sample { double cycles, ns, ghz; };
struct Series {
  std::vector<double> cyc, ns, ghz;
  Sample low(double q = 0.1) const {
    auto v = cyc, w = ns, g = ghz; std::sort(v.begin(), v.end()); std::sort(w.begin(), w.end()); std::sort(g.begin(), g.end());
    if (v.empty()) return {1e30, 1e30, 0};
    return {v[size_t(q * v.size())], w[size_t(q * w.size())], g[g.size() / 2]};
  }
};
constexpr double kTscGhz = 2.1;                          // nominal frequency of the machine the committed kernels were tuned on; only the ns column uses it
inline uint64_t bracket() {                             // ticks between two tsc() calls with nothing in between
  static const uint64_t t = [] { uint64_t m = ~0ull; for (int i = 0; i < 2000; i++) { const uint64_t a = tsc(), b = tsc(); m = std::min(m, b - a); } return m; }();
  return t;
}
template <class F> void sample(Series& s, F&& f, long cal = 2048) {
  const uint64_t o = bracket();
  const uint64_t a = tsc(); chain(cal); const uint64_t b = tsc(); f(); const uint64_t c = tsc(); chain(cal); const uint64_t d = tsc();
  const double tpc = (std::min(b - a, d - c) - o) / double(cal), ticks = double(c - b) - double(o);
  s.cyc.push_back(ticks / tpc); s.ns.push_back(ticks / kTscGhz); s.ghz.push_back(kTscGhz / tpc);
}
struct Rng { uint64_t s = 0x9E3779B97F4A7C15ull; uint32_t u() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 16); } float f() { return (int32_t)u() * 0x1p-31f; } };
}  // namespace lab
