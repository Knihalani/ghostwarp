// Allocation, lookup, colours, registration, scratch memory.
#include "runtime/arena.h"
#include "runtime/arena_internal.h"

#include <atomic>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <thread>
#include <vector>

#include "runtime/ledger.h"
#include "support/gw_test.h"

using namespace gw;

namespace {

char* alloc(size_t n, uint32_t flags = 0) { return static_cast<char*>(rt::arena_alloc(n, flags)); }

// Random allocations and frees against a model. Checks alignment, gaps, contents, and lookups at every interesting address.
TEST(Arena, RandomAllocationsAgainstAModel) {
  struct Block { size_t bytes; uint32_t flags; uint64_t id; uint8_t fill; };
  std::map<uintptr_t, Block> model;
  std::set<uint64_t> ids;
  std::mt19937_64 rng(7);
  const uint64_t live_before = rt::arena_stats().live;
  uint64_t live = 0;
  for (int round = 0; round < 6000; round++) {
    if (model.size() < 300 && rng() % 5 != 0) {
      const size_t bytes = 1 + rng() % (size_t(1) << (rng() % (round % 50 ? 17 : 24)));
      const uint32_t flags = (rng() % 4 ? 0 : GW_MEM_HOST) | (rng() % 2 ? 0 : GW_MEM_ZERO);
      char* p = alloc(bytes, flags);
      ASSERT_NE(p, nullptr);
      ASSERT_EQ(uintptr_t(p) % (bytes > (128 << 10) ? 512 : 256), 0u) << bytes;
      if (flags & GW_MEM_ZERO) for (size_t i = 0; i < bytes; i += 1 + bytes / 61) ASSERT_EQ(p[i], 0);
      const auto next = model.lower_bound(uintptr_t(p));
      if (next != model.end()) {
        ASSERT_GE(next->first, uintptr_t(p) + bytes + 256);
      }
      if (next != model.begin()) {
        ASSERT_LE(std::prev(next)->first + std::prev(next)->second.bytes + 256, uintptr_t(p));
      }
      rt::AllocInfo a;
      ASSERT_TRUE(rt::arena_find(uintptr_t(p) + bytes / 2, &a));
      ASSERT_EQ(a.range, (Range{uintptr_t(p), uintptr_t(p) + bytes}));
      ASSERT_EQ(a.flags & GW_MEM_HOST, flags & GW_MEM_HOST);
      ASSERT_TRUE(ids.insert(a.id).second) << "ids are never used twice";
      const auto fill = uint8_t(rng());
      std::memset(p, fill, bytes);
      model[uintptr_t(p)] = {bytes, flags, a.id, fill};
      live += bytes;
    } else if (!model.empty()) {
      auto it = std::next(model.begin(), ptrdiff_t(rng() % model.size()));
      const char* p = reinterpret_cast<const char*>(it->first);
      const Block b = it->second;
      for (size_t i = 0; i < b.bytes; i += 1 + b.bytes / 61) ASSERT_EQ(uint8_t(p[i]), b.fill);
      rt::AllocInfo behind;
      ASSERT_FALSE(rt::arena_find(it->first + b.bytes, &behind)) << "the gap belongs to nobody";
      ASSERT_TRUE(rt::arena_free(const_cast<char*>(p)));
      ASSERT_FALSE(rt::arena_free(const_cast<char*>(p)));
      ASSERT_EQ(rt::arena_range(it->first).size(), 0u);
      live -= b.bytes;
      model.erase(it);
    }
    ASSERT_EQ(rt::arena_stats().live, live_before + live);
  }
  for (auto& [p, b] : model) EXPECT_TRUE(rt::arena_free(reinterpret_cast<void*>(p)));
}

// A 3-point stencil over arrays whose addresses agree modulo 4 KB runs several times slower, so consecutive allocations must not agree.
TEST(Arena, NeighboursDifferModulo4K) {
  for (size_t bytes : {size_t(4096), size_t(65536), size_t(100000), size_t(1) << 20, size_t(4) << 20, size_t(5000000)}) {
    std::vector<char*> p;
    for (int i = 0; i < 4; i++) p.push_back(alloc(bytes));
    for (size_t i = 1; i < p.size(); i++) {
      for (size_t j = 0; j < i; j++) {
        const size_t d = (uintptr_t(p[i]) - uintptr_t(p[j])) % 4096;
        EXPECT_GE(std::min(d, 4096 - d), 256u) << bytes << ": " << i << " and " << j;
      }
    }
    for (char* q : p) rt::arena_free(q);
  }
}

TEST(Arena, ReusedLargeMemoryIsClearedOnRequest) {
  for (int i = 0; i < 3; i++) {
    char* p = alloc(10 << 20);
    std::memset(p, 77, 10 << 20);
    rt::arena_free(p);
    p = alloc(9 << 20, GW_MEM_ZERO);
    for (size_t k = 0; k < (9u << 20); k += 4093) ASSERT_EQ(p[k], 0);
    rt::arena_free(p);
  }
}

TEST(Arena, RefusesWhatExceedsTheLimit) {
  const rt::ArenaStats s = rt::arena_stats();
  EXPECT_EQ(rt::arena_alloc(s.limit + 1), nullptr);
  EXPECT_EQ(rt::arena_alloc(~size_t(0) - 100), nullptr);
  EXPECT_EQ(rt::arena_alloc(0), nullptr);
  EXPECT_EQ(rt::arena_stats().live, s.live);
}

TEST(Arena, LookupsWhileOtherThreadsAllocate) {
  std::atomic<bool> stop{false};
  std::vector<std::atomic<uintptr_t>> shown(64);
  std::vector<std::thread> threads;
  for (uint32_t t = 0; t < 2; t++) {
    threads.emplace_back([&, t] {
      std::mt19937 rng(t);
      for (int i = 0; i < 20000; i++) {
        char* p = alloc(1 + rng() % 5000);
        shown[rng() % 64] = uintptr_t(p);
        rt::arena_free(p);
      }
      stop = true;
    });
  }
  while (!stop) {
    for (auto& s : shown) {
      const uintptr_t p = s;
      rt::AllocInfo a;
      if (p && rt::arena_find(p, &a)) ASSERT_TRUE(a.range.lo <= p && p < a.range.hi && a.range.size() <= 5000 && a.id);
    }
  }
  for (auto& t : threads) t.join();
}

TEST(Arena, FlagsAreShownAsTheyWereGiven) {
  static char foreign[64];
  const auto flags_of = [](void* p) {
    rt::AllocInfo a{};
    EXPECT_TRUE(rt::arena_find(uintptr_t(p), &a));
    return a.flags;
  };
  for (const uint32_t flags : {uint32_t(GW_MEM_DEVICE), uint32_t(GW_MEM_HOST), uint32_t(GW_MEM_MANAGED)}) {
    void* p = rt::arena_alloc(100, flags);
    EXPECT_EQ(flags_of(p), flags);
    rt::arena_mark(uintptr_t(p), rt::kDying);
    EXPECT_EQ(flags_of(p), flags) << "nobody else needs to know that it will be freed soon";
    rt::arena_free(p);
    ASSERT_EQ(rt::arena_register(foreign, sizeof foreign, flags), GW_OK);
    EXPECT_EQ(flags_of(foreign), flags);
    EXPECT_EQ(rt::arena_unregister(foreign), GW_OK);
  }
}

TEST(Arena, OwnMemoryCannotBeRegistered) {
  char* p = alloc(1000);
  EXPECT_EQ(rt::arena_register(p, 100, GW_MEM_HOST), GW_ERROR_INVALID_VALUE);
  rt::arena_free(p);
  EXPECT_EQ(rt::arena_register(nullptr, 100, GW_MEM_HOST), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(rt::arena_register(&p, 0, GW_MEM_HOST), GW_ERROR_INVALID_VALUE);
}

TEST(Scratch, LeasesAreDistinctAndRecycled) {
  void* first = nullptr;
  {
    rt::ScratchLease a(3 << 20), b(3 << 20), c(1000);
    ASSERT_TRUE(a.data() && b.data() && c.data());
    std::memset(a.data(), 1, a.size());
    std::memset(b.data(), 2, b.size());
    std::memset(c.data(), 3, c.size());
    EXPECT_EQ(static_cast<char*>(a.data())[a.size() - 1], 1);
    EXPECT_EQ(rt::arena_range(uintptr_t(a.data())).size(), 0u) << "outside the device window";
    rt::ScratchLease moved = std::move(a);
    EXPECT_EQ(a.data(), nullptr);
    first = moved.data();
  }
  bool again = false;
  for (int i = 0; i < 20; i++) again |= std::abs(static_cast<char*>(rt::ScratchLease(3 << 20).data()) - static_cast<char*>(first)) < (3 << 20);
  EXPECT_TRUE(again) << "the mapping is used again";
}

}  // namespace
