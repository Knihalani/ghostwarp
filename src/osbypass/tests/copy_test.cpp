// Every route against the reference: all lengths up to 700 at many alignments, between unmapped pages so that one byte too many is a crash.
#include "osbypass/copy.h"

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <cstring>
#include <random>
#include <vector>

#include "osbypass/copy_kernels.h"

using namespace gw::os;

namespace {

// n bytes between two pages without access.
struct Fenced {
  char *map, *lo, *hi;
  size_t bytes;
  explicit Fenced(size_t n) : bytes(((n + 4095) & ~size_t(4095)) + 8192) {
    map = static_cast<char*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    mprotect(map, 4096, PROT_NONE);
    mprotect(map + bytes - 4096, 4096, PROT_NONE);
    lo = map + 4096;
    hi = map + bytes - 4096;
  }
  ~Fenced() { munmap(map, bytes); }
};

using Copy = void (*)(char*, const char*, size_t) noexcept;
using Fill = void (*)(char*, uint32_t, size_t) noexcept;
struct CopyRoute { const char* name; Copy f; bool avx512; };
struct FillRoute { const char* name; Fill f; bool avx512; };
const CopyRoute kCopies[] = {{"cached avx2", copy_cached_avx2, false}, {"stream avx2", copy_stream_avx2, false},
                             {"cached avx512", copy_cached_avx512, true}, {"stream avx512", copy_stream_avx512, true},
                             {"far avx512", copy_far_avx512, true}};
const FillRoute kFills[] = {{"cached avx2", fill_cached_avx2, false}, {"stream avx2", fill_stream_avx2, false},
                            {"cached avx512", fill_cached_avx512, true}, {"stream avx512", fill_stream_avx512, true}};
bool usable(bool avx512) { return !avx512 || (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") && __builtin_cpu_supports("avx512vl")); }

void random_bytes(char* p, size_t n, uint64_t seed) {
  std::mt19937_64 rng(seed);
  for (size_t i = 0; i < n; i++) p[i] = char(rng());
}

TEST(Copy, AllLengthsAndAlignmentsNextToUnmappedPages) {
  Fenced src(8192), dst(8192);
  random_bytes(src.lo, 8192, 1);
  std::vector<char> want(8192);
  for (const auto& r : kCopies) {
    if (!usable(r.avx512)) continue;
    for (size_t n = 0; n <= 700; n++) {
      for (size_t a = 0; a < 64; a += n < 200 ? 1 : 7) {
        const size_t b = (a * 29 + n * 13) % 64;
        // once at the end of both pages, once at the start
        for (int at_end = 0; at_end < 2; at_end++) {
          char* d = at_end ? dst.hi - n - a : dst.lo + a;
          const char* s = at_end ? src.hi - n - b % 2 * b : src.lo + b;
          std::memset(dst.lo, 0x5A, 8192);
          std::memset(want.data(), 0x5A, 8192);
          copy_reference(want.data() + (d - dst.lo), s, n);
          r.f(d, s, n);
          ASSERT_EQ(std::memcmp(want.data(), dst.lo, 8192), 0) << r.name << " n=" << n << " dst%64=" << uintptr_t(d) % 64 << " src%64=" << uintptr_t(s) % 64;
        }
      }
    }
  }
}

TEST(Copy, LongRandom) {
  constexpr size_t kMax = 3u << 20;
  Fenced src(kMax), dst(kMax);
  random_bytes(src.lo, kMax, 2);
  std::vector<char> want(kMax);
  std::mt19937_64 rng(3);
  for (int k = 0; k < 60; k++) {
    const size_t n = rng() % (kMax >> (rng() % 8)), a = rng() % (kMax - n + 1), b = rng() % (kMax - n + 1);
    for (const auto& r : kCopies) {
      if (!usable(r.avx512)) continue;
      std::memset(dst.lo, 1, kMax);
      std::memset(want.data(), 1, kMax);
      copy_reference(want.data() + a, src.lo + b, n);
      r.f(dst.lo + a, src.lo + b, n);
      ASSERT_EQ(std::memcmp(want.data(), dst.lo, kMax), 0) << r.name << " n=" << n << " a=" << a << " b=" << b;
    }
  }
}

TEST(Fill, AllLengthsAndAlignmentsNextToUnmappedPages) {
  Fenced dst(8192);
  std::vector<char> want(8192);
  const uint32_t pattern = 0x81C3E70F;
  for (const auto& r : kFills) {
    if (!usable(r.avx512)) continue;
    for (size_t n = 0; n <= 900; n += n < 300 ? 1 : 3) {
      for (size_t a = 0; a < 64; a++) {
        for (int at_end = 0; at_end < 2; at_end++) {
          char* d = at_end ? dst.hi - n - a : dst.lo + a;
          std::memset(dst.lo, 0x5A, 8192);
          std::memset(want.data(), 0x5A, 8192);
          fill_reference(want.data() + (d - dst.lo), pattern, n);
          r.f(d, pattern, n);
          ASSERT_EQ(std::memcmp(want.data(), dst.lo, 8192), 0) << r.name << " n=" << n << " dst%64=" << uintptr_t(d) % 64;
        }
      }
    }
  }
}

TEST(Copy, RoutesAndDispatch) {
  std::vector<char> a(200000), b(200000, 0);
  random_bytes(a.data(), a.size(), 4);
  for (const Route r : {Route::Cached, Route::Stream, Route::Far}) {
    std::fill(b.begin(), b.end(), 1);
    copy(r, b.data() + 1, a.data() + 3, 190001);
    EXPECT_EQ(std::memcmp(b.data() + 1, a.data() + 3, 190001), 0);
    fill(r, b.data(), 0, b.size());
    EXPECT_EQ(std::count(b.begin(), b.end(), 0), 200000);
  }
  EXPECT_EQ(copy_route(100000, 1), Route::Cached);
  EXPECT_NE(copy_route(size_t(1) << 30, 4), Route::Cached);
  EXPECT_EQ(fill_route(size_t(1) << 30, 4), Route::Stream);
}

}  // namespace
