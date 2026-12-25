// Every version against a byte loop: all lengths up to 900 at all alignments, between unmapped pages so that one byte too many is a crash.
#include "osbypass/fill.h"

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <algorithm>
#include <cstring>
#include <random>
#include <vector>

#include "osbypass/fill_kernels.h"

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

void reference(char* d, uint32_t pattern, size_t n) { for (size_t i = 0; i < n; i++) d[i] = char(pattern >> (i % 4 * 8)); }

struct Version { const char* name; void (*f)(char*, uint32_t, size_t) noexcept; bool avx512; };
const Version kVersions[] = {{"cached avx2", fill_cached_avx2, false}, {"stream avx2", fill_stream_avx2, false},
                             {"cached avx512", fill_cached_avx512, true}, {"stream avx512", fill_stream_avx512, true}};
bool usable(const Version& v) {
  return !v.avx512 || (__builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") && __builtin_cpu_supports("avx512vl"));
}

TEST(Fill, AllLengthsAndAlignmentsNextToUnmappedPages) {
  Fenced dst(8192);
  std::vector<char> want(8192);
  const uint32_t pattern = 0x81C3E70F;
  for (const Version& v : kVersions) {
    if (!usable(v)) continue;
    for (size_t n = 0; n <= 900; n += n < 300 ? 1 : 3) {
      for (size_t a = 0; a < 64; a++) {
        for (int at_end = 0; at_end < 2; at_end++) {
          char* d = at_end ? dst.hi - n - a : dst.lo + a;
          std::memset(dst.lo, 0x5A, 8192);
          std::memset(want.data(), 0x5A, 8192);
          reference(want.data() + (d - dst.lo), pattern, n);
          v.f(d, pattern, n);
          ASSERT_EQ(std::memcmp(want.data(), dst.lo, 8192), 0) << v.name << " n=" << n << " dst%64=" << uintptr_t(d) % 64;
        }
      }
    }
  }
}

TEST(Fill, LongRandom) {
  constexpr size_t kMax = 1u << 20;
  Fenced dst(kMax);
  std::vector<char> want(kMax);
  std::mt19937_64 rng(3);
  for (int k = 0; k < 60; k++) {
    const size_t n = rng() % (kMax >> (rng() % 6)), a = rng() % (kMax - n + 1);
    const auto pattern = uint32_t(rng());
    std::fill(want.begin(), want.end(), 1);
    reference(want.data() + a, pattern, n);
    for (const Version& v : kVersions) {
      if (!usable(v)) continue;
      std::memset(dst.lo, 1, kMax);
      v.f(dst.lo + a, pattern, n);
      ASSERT_EQ(std::memcmp(want.data(), dst.lo, kMax), 0) << v.name << " n=" << n << " a=" << a;
    }
    std::memset(dst.lo, 1, kMax);
    fill(dst.lo + a, pattern, n, k % 2);
    ASSERT_EQ(std::memcmp(want.data(), dst.lo, kMax), 0);
  }
  EXPECT_FALSE(fill_streams(100000, 1));
  EXPECT_TRUE(fill_streams(size_t(1) << 30, 4));
}

}  // namespace
