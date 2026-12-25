#include "osbypass/bigheap.h"

#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>
#include <random>
#include <thread>
#include <vector>

using namespace gw::os;

namespace {

constexpr size_t MB = 1u << 20;

// Marks every page of a block, so that blocks that share a page are found out.
void stamp(char* p, size_t n, uint64_t tag) {
  for (size_t i = 0; i + 8 <= n; i += 4096) std::memcpy(p + i, &tag, 8), tag++;
  std::memcpy(p + n - 8, &tag, 8);
}
bool stamped(const char* p, size_t n, uint64_t tag, size_t upto) {
  uint64_t v;
  for (size_t i = 0; i + 8 <= n; i += 4096, tag++) {
    std::memcpy(&v, p + i, 8);
    if (i + 8 <= upto && v != tag && i + 8 <= n - 8) return false;
  }
  std::memcpy(&v, p + n - 8, 8);
  return upto < n || v == tag;
}

TEST(BigHeap, RefusesWhatBelongsElsewhere) {
  EXPECT_EQ(big_alloc(kBigBlock - 1), nullptr);
  EXPECT_EQ(big_alloc(~size_t(0)), nullptr);
  EXPECT_EQ(big_alloc(size_t(1) << 50), nullptr);
  EXPECT_EQ(big_alloc(8 * MB, 4 * MB), nullptr);
  int local;
  EXPECT_FALSE(big_owns(&local));
  EXPECT_FALSE(big_owns(nullptr));
  EXPECT_EQ(big_size(&local), 0u);
}

TEST(BigHeap, RandomProgram) {
  std::mt19937_64 rng(7);
  struct Block { char* p; size_t n; uint64_t tag; };
  std::vector<Block> live;
  size_t total = 0;
  for (int step = 0; step < 600; step++) {
    const uint64_t what = rng() % 8;
    if (what < 4 && total < 300 * MB) {
      const size_t n = kBigBlock + rng() % (30 * MB), align = size_t(1) << (rng() % 22);
      const bool zero = rng() % 3 == 0;
      char* p = static_cast<char*>(big_alloc(n, align, zero));
      ASSERT_NE(p, nullptr);
      ASSERT_EQ(uintptr_t(p) % align, 0u);
      ASSERT_TRUE(big_owns(p) && big_owns(p + n - 1));
      ASSERT_GE(big_size(p), n);
      if (zero) for (size_t i = 0; i < n; i += 509) ASSERT_EQ(p[i], 0);
      live.push_back({p, n, rng()});
      stamp(p, n, live.back().tag);
      total += n;
    } else if (!live.empty()) {
      const size_t i = rng() % live.size();
      Block& b = live[i];
      ASSERT_TRUE(stamped(b.p, b.n, b.tag, b.n)) << step;
      if (what < 6) {
        const size_t n = kBigBlock + rng() % (40 * MB);
        char* q = static_cast<char*>(big_realloc(b.p, n));
        ASSERT_NE(q, nullptr);
        ASSERT_TRUE(stamped(q, b.n, b.tag, std::min(n, b.n))) << step << " " << b.n << " -> " << n;
        total += n - b.n;
        b.p = q, b.n = n;
        stamp(q, n, b.tag);
      } else {
        big_free(b.p);
        total -= b.n;
        live.erase(live.begin() + long(i));
      }
    }
    if (step % 97 == 0) big_trim();
  }
  for (const Block& b : live) {
    ASSERT_TRUE(stamped(b.p, b.n, b.tag, b.n));
    big_free(b.p);
  }
  EXPECT_EQ(big_stats().live, 0u);
  big_trim();
  EXPECT_EQ(big_stats().cached, 0u);
}

TEST(BigHeap, FreedPagesAreFoundAgain) {
  for (const size_t n : {4 * MB, 5 * MB, 16 * MB, 17 * MB + 100, 18 * MB - 5000, 40 * MB}) {
    void* p = big_alloc(n);
    std::memset(p, 1, n);
    big_free(p);
    const uint64_t warm = big_stats().warm_allocs;
    for (int k = 1; k < 20; k++) {   // whatever the colour of the next block is
      big_free(big_alloc(n));
      EXPECT_EQ(big_stats().warm_allocs, warm + k) << n;
    }
  }
}

TEST(BigHeap, CongruentPlaces) {
  char* p = static_cast<char*>(big_alloc_at(8 * MB, 0x12345678));
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(uintptr_t(p) % (2 * MB), 0x12345678 % (2 * MB));
  p[8 * MB - 1] = 1;
  big_free(p);
}

TEST(BigHeap, ManyThreads) {
  std::vector<std::thread> t;
  std::atomic<int> bad{0};
  for (int k = 0; k < 6; k++) {
    t.emplace_back([k, &bad] {
      std::mt19937_64 rng(k);
      for (int i = 0; i < 60; i++) {
        const size_t n = kBigBlock + rng() % (6 * MB);
        char* p = static_cast<char*>(big_alloc(n));
        if (!p) { bad++; continue; }
        const uint64_t tag = rng();
        stamp(p, n, tag);
        if (i % 3 == 0) {
          const size_t m = n * 2;
          char* q = static_cast<char*>(big_realloc(p, m));
          if (!q || !stamped(q, n, tag, n - 8)) bad++;
          p = q;
        } else if (!stamped(p, n, tag, n)) {
          bad++;
        }
        big_free(p);
      }
    });
  }
  for (auto& x : t) x.join();
  EXPECT_EQ(bad, 0);
}

TEST(BigHeap, WorksInAForkedChild) {
  char* p = static_cast<char*>(big_alloc(8 * MB));
  std::memset(p, 5, 8 * MB);
  const pid_t pid = fork();
  if (pid == 0) {
    p[100] = 6;
    char* q = static_cast<char*>(big_alloc(8 * MB));
    if (!q) _exit(1);
    std::memset(q, 1, 8 * MB);
    big_free(p);
    big_free(q);
    _exit(0);
  }
  int status = 1;
  waitpid(pid, &status, 0);
  EXPECT_EQ(status, 0);
  EXPECT_EQ(p[100], 5);
  big_free(p);
}

}  // namespace
