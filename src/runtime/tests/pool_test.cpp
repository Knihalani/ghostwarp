// Regions, teams, the lead and fault containment. Built three times: as configured, with a random schedule, and with more slots than CPUs.
#include "runtime/pool.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#include "base/abi.h"
#include "runtime/tests/sanitizers.h"
#include "support/gw_test.h"

using namespace gw;

namespace {

// Calls parallel_for with a lambda (chunk, slot).
template <class Body> rt::Fault each_chunk(uint32_t nchunks, uint32_t grain, const Body& body, const rt::RegionOptions& opt = {}) {
  return rt::parallel_for(nchunks, grain, [](void* c, uint32_t b, uint32_t e, uint32_t slot) {
    for (; b < e; b++) (*static_cast<const Body*>(c))(b, slot);
  }, const_cast<Body*>(&body), opt);
}
template <class Body> rt::Fault each_rank(uint32_t ranks, const Body& body) {
  return rt::run_team(ranks, [](void* c, uint32_t rank, uint32_t n, rt::Team& team) { (*static_cast<const Body*>(c))(rank, n, team); }, const_cast<Body*>(&body));
}

void write_to_address_8() { write_to_wild_address(8); }

void expect_pool_works() {
  std::atomic<int> n{0};
  EXPECT_EQ(each_chunk(100, 1, [&](uint32_t, uint32_t) { n++; }), rt::kNoFault);
  EXPECT_EQ(n.load(), 100);
}

// Every chunk runs exactly once, whatever the shape of the region, from several host threads at the same time. A chunk writes plain memory, so that a region
// that ends too early or a chunk that runs twice shows up as a wrong value (and in a thread sanitizer).
TEST(Pool, RandomRegionsFromSeveralThreads) {
  auto host = [](uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<uint32_t> hits;
    for (int round = 0; round < 1500; round++) {
      const uint32_t n = rng() % 4 ? 1 + rng() % 12 : 1 + rng() % 700, grain = 1 + rng() % 5;
      hits.assign(n, 0);
      rt::RegionOptions opt;
      opt.ascending = rng() % 8 == 0;
      ASSERT_EQ(each_chunk(n, grain, [&](uint32_t c, uint32_t) { hits[c]++; }, opt), rt::kNoFault);
      for (uint32_t c = 0; c < n; c++) ASSERT_EQ(hits[c], 1u) << "chunk " << c << " of " << n << " in round " << round;
    }
  };
  std::vector<std::thread> threads;
  for (uint32_t t = 0; t < 3; t++) threads.emplace_back(host, t + 1);
  for (auto& t : threads) t.join();
}

// Tiny regions back to back, so that a worker is often still looking for something to steal when the next region is posted. A thief once overwrote the range that it
// had just been given, and the chunks were lost.
TEST(Pool, TinyRegionsBackToBack) {
  auto host = [](uint32_t seed, int rounds) {
    std::mt19937 rng(seed);
    uint32_t hits[24];
    for (int round = 0; round < rounds; round++) {
      const uint32_t n = 1 + rng() % 24, grain = 1 + rng() % 3;
      std::fill_n(hits, n, 0);
      ASSERT_EQ(each_chunk(n, grain, [&](uint32_t c, uint32_t) { hits[c]++; }), rt::kNoFault);
      for (uint32_t c = 0; c < n; c++) ASSERT_EQ(hits[c], 1u) << "chunk " << c << " of " << n << " in round " << round;
      if (rng() % 16 == 0) for (volatile uint32_t i = rng() % 4096; i > 0; i = i - 1) {}  // the gap between regions varies, too
    }
  };
  host(1, 20000);
  for (uint32_t hosts = 2; hosts <= 4; hosts++) {
    std::vector<std::thread> threads;
    for (uint32_t t = 0; t < hosts; t++) threads.emplace_back(host, 10 * hosts + t, 2000);
    for (auto& t : threads) t.join();
  }
}

// Workers that wake up late find that others have taken their chunks, and then steal some themselves. The chunks that such a worker had finished in an earlier region
// were once counted again.
TEST(Pool, LateWorkers) {
  const uint32_t slots = rt::num_slots();
  std::mt19937 rng(3);
  std::vector<uint32_t> hits;
  for (int round = 0; round < 150; round++) {
    if (round % 2) std::this_thread::sleep_for(std::chrono::microseconds(1200));  // now they are asleep
    const uint32_t n = slots * (2 + rng() % 3), us = 3 + rng() % 12;
    hits.assign(n, 0);
    ASSERT_EQ(each_chunk(n, 1, [&](uint32_t c, uint32_t) {
      hits[c]++;
      if (c < n / slots) return;       // the leader is done with its own chunks at once
      for (const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(us); std::chrono::steady_clock::now() < end;) {}
    }), rt::kNoFault);
    for (uint32_t c = 0; c < n; c++) ASSERT_EQ(hits[c], 1u) << "chunk " << c << " of " << n << " in round " << round;
  }
}

TEST(Pool, SlotsAreNotSharedByRunningThreads) {
  std::vector<std::atomic<int>> users(rt::num_slots());
  for (int round = 0; round < 300; round++) {
    each_chunk(37, 1, [&](uint32_t, uint32_t slot) {
      EXPECT_EQ(users[slot].fetch_add(1), 0);
      EXPECT_EQ(slot, rt::current_slot());
      for (volatile int i = 0; i < 50; i = i + 1) {}
      users[slot]--;
    });
  }
}

TEST(Pool, WorkIsStolenFromSlowSlots) {
  if (rt::num_slots() < 2) GTEST_SKIP() << "needs two slots";
  // All the work is in the first chunks, which belong to one slot. The others take most of it.
  std::vector<std::atomic<int>> by_slot(rt::num_slots());
  each_chunk(64, 1, [&](uint32_t c, uint32_t slot) {
    if (c < 64 / rt::num_slots()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    by_slot[slot] += c < 64 / rt::num_slots();
  });
  int slots_with_work = 0;
  for (auto& n : by_slot) slots_with_work += n > 0;
  EXPECT_GT(slots_with_work, 1);
}

TEST(Pool, SleepingWorkersWakeUp) {
  for (int round = 0; round < 5; round++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    expect_pool_works();
  }
}

TEST(Pool, FaultsEndTheRegionAndNothingElse) {
  for (int round = 0; round < 50; round++) {
    const uint32_t n = 1 + uint32_t(round) * 7 % 90, bad = uint32_t(round) * 31 % n;
    const rt::Fault f = each_chunk(n, 1 + uint32_t(round) % 3, [&](uint32_t c, uint32_t) { if (c == bad) write_to_address_8(); });
    ASSERT_EQ(f, rt::fault_at(8)) << round;
    ASSERT_FALSE(rt::in_region());
    expect_pool_works();
  }
}
TEST(Pool, FaultsInEveryChunk) {
  EXPECT_EQ(each_chunk(200, 1, [](uint32_t, uint32_t) { write_to_address_8(); }), rt::fault_at(8));
  expect_pool_works();
}
TEST(Pool, FaultsInNestedAscendingAndInlineRegions) {
  EXPECT_EQ(each_chunk(8, 1, [](uint32_t c, uint32_t) { each_chunk(4, 1, [&](uint32_t d, uint32_t) { if (c == 3 && d == 2) write_to_address_8(); }); }), rt::fault_at(8));
  expect_pool_works();
  rt::RegionOptions ascending;
  ascending.ascending = true;
  EXPECT_EQ(each_chunk(50, 1, [](uint32_t c, uint32_t) { if (c == 20) write_to_address_8(); }, ascending), rt::fault_at(8));
  expect_pool_works();
  EXPECT_EQ(rt::run_inline(3, [](void*, uint32_t, uint32_t, uint32_t) { write_to_address_8(); }, nullptr), rt::fault_at(8));
  EXPECT_FALSE(rt::in_region());
  expect_pool_works();
}
TEST(Pool, WorkerStateSurvivesAFault) {
  // The mode of floating point and the depth of nesting are back to normal in the next region.
  each_chunk(64, 1, [](uint32_t, uint32_t) { write_to_address_8(); }, {.mxcsr = 0x9FC0});
  volatile float tiny = 1e-39f;
  each_chunk(64, 1, [&](uint32_t, uint32_t) {
    EXPECT_GT(tiny * 2.0f, 0.0f);
    EXPECT_TRUE(rt::in_region());
  });
}
TEST(Pool, TrapsAndIllegalInstructions) {
  EXPECT_EQ(rt::fault_code(each_chunk(9, 1, [](uint32_t c, uint32_t) { if (c == 5) gw_rt_trap(nullptr, nullptr, GW_ERROR_LAUNCH_FAILURE, 17); })), GW_ERROR_LAUNCH_FAILURE);
  EXPECT_EQ(rt::fault_code(each_chunk(9, 1, [](uint32_t c, uint32_t) { if (c == 5) gw_rt_assert("x > 0", "f.cu", 3, "k"); })), GW_ERROR_ASSERT);
  EXPECT_EQ(rt::fault_code(each_chunk(9, 1, [](uint32_t c, uint32_t) { if (c == 5) __builtin_trap(); })), GW_ERROR_LAUNCH_FAILURE);
  volatile int zero = 0;
  EXPECT_EQ(rt::fault_code(each_chunk(9, 1, [&](uint32_t c, uint32_t) { if (c == 5) { volatile int x = 7 / zero; (void)x; } })), GW_ERROR_LAUNCH_FAILURE);
  expect_pool_works();
}

int recurse(volatile char* p, int depth) {
  volatile char frame[4096];
  frame[0] = p ? char(p[0] + 1) : char(1);
  return depth == 0 ? frame[0] : recurse(frame, depth - 1) + frame[0];
}
TEST(Pool, StackOverflowIsAnErrorOfTheLaunch) {
  EXPECT_EQ(rt::fault_code(each_chunk(9, 1, [](uint32_t c, uint32_t) { if (c == 5) recurse(nullptr, 1 << 20); })), GW_ERROR_LAUNCH_FAILURE);
  expect_pool_works();
}

TEST(Pool, WaitingChunksGiveUpAfterAFault) {
  if (rt::num_slots() < 2) GTEST_SKIP() << "needs two slots";
  // Chunk 1 waits for chunk 0, which dies: without gw_rt_spin's check the region would never end.
  rt::RegionOptions opt;
  opt.ascending = true;
  std::atomic<bool> never{false};
  EXPECT_EQ(each_chunk(2, 1, [&](uint32_t c, uint32_t) {
    if (c == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      write_to_address_8();
    }
    while (!never) gw_rt_spin(nullptr, nullptr);
  }, opt), rt::fault_at(8));
  expect_pool_works();
}

TEST(Pool, WorkerMemoryEndsAtAGuardPage) {
  ASSERT_EQ(rt::reserve_worker_memory(100000, 3000000, 0), GW_OK);
  EXPECT_NE(each_chunk(1, 1, [](uint32_t, uint32_t slot) {
    WorkerCtx& c = rt::worker_ctx(slot);
    std::memset(c.shared, 1, c.shared_cap);
    c.shared[c.shared_cap] = 1;
  }), rt::kNoFault);
  expect_pool_works();
}

TEST(Pool, BackgroundThreadsLeaveNothingUndone) {
  for (uint32_t n : {1u, rt::num_slots(), 0u}) {
    rt::set_background_threads(n);
    for (int i = 0; i < 100; i++) expect_pool_works();
  }
}

TEST(Pool, FpFlagsOfAllSlotsAreCollected) {
  volatile float tiny = 1e-39f;
  for (uint32_t chunk = 0; chunk < 64; chunk += 7) {
    uint32_t flags = 0;
    rt::RegionOptions opt;
    opt.fp_flags = &flags;
    each_chunk(64, 1, [&](uint32_t c, uint32_t) { if (c == chunk) { volatile float x = tiny * 2.0f; (void)x; } }, opt);
    EXPECT_TRUE(flags & 2) << chunk;
    each_chunk(64, 1, [](uint32_t, uint32_t) {}, opt);
    EXPECT_FALSE(flags & 2) << chunk;
  }
}

// ---- teams -------------------------------------------------------------------------------------------------------------------

TEST(Team, BarriersSeparatePhases) {
  for (uint32_t ranks = 1; ranks <= rt::num_slots(); ranks++) {
    std::vector<uint32_t> phase(ranks, 0);
    ASSERT_EQ(each_rank(ranks, [&](uint32_t rank, uint32_t n, rt::Team& team) {
      EXPECT_EQ(n, ranks);
      for (uint32_t p = 1; p <= 200; p++) {
        phase[rank] = p;
        team.wait(rank);
        for (uint32_t r = 0; r < ranks; r++) EXPECT_EQ(phase[r], p);
        team.wait(rank);
      }
    }), rt::kNoFault);
  }
}
TEST(Team, StealHandsOutEveryIndexOnce) {
  std::vector<uint32_t> hits(500, 0);
  each_rank(rt::num_slots(), [&](uint32_t rank, uint32_t, rt::Team& team) {
    for (uint32_t round = 1; round <= 20; round++) {
      for (uint32_t i; team.steal(&i, 500);) hits[i]++;
      team.wait(rank);
      if (rank == 0) for (uint32_t h : hits) EXPECT_EQ(h, round);
      team.wait(rank);
    }
  });
}
TEST(Team, FaultsUnwindTheRanksThatWait) {
  const uint32_t ranks = rt::num_slots();
  for (int round = 0; round < 40; round++) {
    const uint32_t bad = uint32_t(round) % ranks;
    ASSERT_EQ(each_rank(ranks, [&](uint32_t rank, uint32_t, rt::Team& team) {
      for (int i = 0; i < 3; i++) team.wait(rank);
      if (rank == bad) write_to_address_8();
      if (round % 2) team.await(bad, 1);
      for (;;) team.wait(rank);
    }), rt::fault_at(8));
    expect_pool_works();
  }
}
TEST(Team, InsideARegionThereIsOneRank) {
  std::atomic<int> n{0};
  each_chunk(6, 1, [&](uint32_t, uint32_t) {
    each_rank(4, [&](uint32_t rank, uint32_t ranks, rt::Team& team) {
      EXPECT_EQ(rank, 0u);
      EXPECT_EQ(ranks, 1u);
      uint32_t i;
      while (team.steal(&i, 3)) n++;
      team.wait(0);
      team.post(0, 5);
      team.await(0, 5);
    });
  });
  EXPECT_EQ(n.load(), 18);
}
TEST(Team, ManyShortTeamsFromSeveralThreads) {
  auto host = [] {
    for (int i = 0; i < 300; i++) {
      std::atomic<uint32_t> sum{0};
      const uint32_t ranks = rt::num_slots();
      each_rank(ranks, [&](uint32_t rank, uint32_t, rt::Team& team) {
        sum += rank;
        team.wait(rank);
        EXPECT_EQ(sum.load(), ranks * (ranks - 1) / 2);
      });
    }
  };
  std::thread a(host), b(host);
  a.join();
  b.join();
}

// ---- the lead ------------------------------------------------------------------------------------------------------------------

TEST(Lead, IsExclusiveAndRecursive) {
  int counter = 0;                   // no atomic: the lead protects it
  auto host = [&] {
    for (int i = 0; i < 2000; i++) {
      const rt::Lead outer;
      const rt::Lead inner;
      counter++;
      if (i % 50 == 0) rt::parallel_for(3, 1, [](void*, uint32_t, uint32_t, uint32_t) {}, nullptr);
    }
  };
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; t++) threads.emplace_back(host);
  for (auto& t : threads) t.join();
  EXPECT_EQ(counter, 8000);
}
TEST(Lead, NobodyStarves) {
  // One thread leads again and again without a pause. Another one wants the lead ten times.
  std::atomic<bool> stop{false};
  std::thread greedy([&] {
    while (!stop) {
      const rt::Lead lead;
      for (volatile int i = 0; i < 2000; i = i + 1) {}
    }
  });
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < 10; i++) {
    const rt::Lead lead;
  }
  stop = true;
  greedy.join();
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
}

}  // namespace
