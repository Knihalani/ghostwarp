#include <immintrin.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <numeric>
#include <thread>
#include <vector>

#include "ghostwarp/fastpath.h"
#include "runtime/arena.h"
#include "runtime/device.h"
#include "runtime/ledger.h"
#include "runtime/pool.h"
#include "runtime/trace.h"
#include "support/fake_plan.h"
#include "support/gw_test.h"

using namespace gw;

TEST(PoolContract, CoversEveryChunkOnce) {
  std::vector<std::atomic<int>> hits(1000);
  EXPECT_EQ(rt::parallel_for(1000, 3, [](void* c, uint32_t b, uint32_t e, uint32_t slot) {
    EXPECT_LT(slot, rt::num_slots()); EXPECT_TRUE(rt::in_region());
    for (; b < e; b++) (*static_cast<std::vector<std::atomic<int>>*>(c))[b]++;
  }, &hits), rt::kNoFault);
  for (auto& h : hits) EXPECT_EQ(h.load(), 1);
  EXPECT_FALSE(rt::in_region());
}
TEST(PoolContract, NestedRegionsRunInline) {
  std::atomic<int> n{0};
  rt::parallel_for(4, 1, [](void* c, uint32_t b, uint32_t e, uint32_t slot) {
    for (; b < e; b++) rt::parallel_for(5, 1, [](void* c2, uint32_t b2, uint32_t e2, uint32_t) { *static_cast<std::atomic<int>*>(c2) += int(e2 - b2); }, c);
    EXPECT_EQ(rt::current_slot(), slot);
  }, &n);
  EXPECT_EQ(n.load(), 20);
}
TEST(PoolContract, WorkerMemoryIsLargeEnough) {
  ASSERT_EQ(rt::reserve_worker_memory(1 << 17, 1 << 21, 1 << 21), GW_OK);
  for (uint32_t s = 0; s < rt::num_slots(); s++) {
    WorkerCtx& c = rt::worker_ctx(s);
    EXPECT_GE(c.shared_cap, size_t(1) << 17); EXPECT_GE(c.frame_cap, size_t(1) << 21); EXPECT_GE(c.scratch_cap, size_t(1) << 21);
    EXPECT_EQ(uintptr_t(c.shared) % 64, 0u); std::memset(c.frame, 1, c.frame_cap);
  }
}
// Library code of two host threads keeps data in scratch from one region to the next. Lead makes that safe.
TEST(PoolContract, HostThreadsTakeTurns) {
  auto work = [](uint32_t tag) {
    for (int round = 0; round < 200; round++) {
      rt::Lead lead;
      ASSERT_EQ(lead.slot(), rt::current_slot());
      uint32_t* scratch = reinterpret_cast<uint32_t*>(rt::worker_ctx(lead.slot()).scratch);
      std::fill_n(scratch, 1000, tag);
      std::atomic<uint32_t> sum{0};
      struct Ctx { const uint32_t* data; std::atomic<uint32_t>* sum; } ctx{scratch, &sum};
      rt::parallel_for(10, 1, [](void* c, uint32_t b, uint32_t e, uint32_t) {
        const Ctx& x = *static_cast<Ctx*>(c);
        *x.sum += std::accumulate(x.data + b * 100, x.data + e * 100, 0u);
      }, &ctx);
      ASSERT_EQ(sum.load(), 1000 * tag);
      ASSERT_TRUE(std::all_of(scratch, scratch + 1000, [&](uint32_t v) { return v == tag; }));
    }
  };
  std::thread a(work, 1), b(work, 2);
  a.join();
  b.join();
}
TEST(PoolContract, SetsMxcsrAndReportsDenormals) {
  const uint32_t before = _mm_getcsr();
  volatile float tiny = 1e-39f, result = -1;
  struct Ctx { volatile float *in, *out; } ctx{&tiny, &result};
  const rt::RegionFn doubled = [](void* c, uint32_t, uint32_t, uint32_t) { *static_cast<Ctx*>(c)->out = *static_cast<Ctx*>(c)->in * 2.0f; };
  uint32_t flags = 0;
  rt::RegionOptions opt;
  opt.fp_flags = &flags;
  rt::parallel_for(1, 1, doubled, &ctx, opt);
  EXPECT_GT(result, 0.0f);
  EXPECT_TRUE(flags & 2);
  opt.mxcsr = 0x9FC0;
  rt::run_inline(1, doubled, &ctx, opt);
  EXPECT_EQ(result, 0.0f);
  tiny = 1.0f;
  opt.mxcsr = 0x1F80;
  rt::run_inline(1, doubled, &ctx, opt);
  EXPECT_FALSE(flags & 2);
  EXPECT_EQ(_mm_getcsr() & ~0x3fu, before & ~0x3fu);
}
TEST(PoolContract, AscendingChunksMayWaitForEarlierOnes) {
  std::atomic<uint32_t> done{0};
  rt::RegionOptions opt;
  opt.ascending = true;
  EXPECT_EQ(rt::parallel_for(200, 1, [](void* c, uint32_t b, uint32_t e, uint32_t) {
    auto& turn = *static_cast<std::atomic<uint32_t>*>(c);
    for (; b < e; b++) {
      while (turn.load() != b) std::this_thread::yield();
      turn++;
    }
  }, &done, opt), rt::kNoFault);
  EXPECT_EQ(done.load(), 200u);
}
TEST(PoolContract, TeamsWaitForSingleRanks) {
  const uint32_t ranks = rt::num_slots();
  std::vector<uint32_t> last(ranks);
  // Rank r may do step s when rank r-1 has: a wavefront without barriers.
  EXPECT_EQ(rt::run_team(ranks, [](void* c, uint32_t rank, uint32_t, rt::Team& team) {
    auto& v = *static_cast<std::vector<uint32_t>*>(c);
    for (uint32_t s = 1; s <= 500; s++) {
      if (rank > 0) { team.await(rank - 1, s); EXPECT_GE(__atomic_load_n(&v[rank - 1], __ATOMIC_RELAXED), s); }
      __atomic_store_n(&v[rank], s, __ATOMIC_RELAXED);
      team.post(rank, s);
    }
    team.wait(rank);
  }, &last), rt::kNoFault);
  for (uint32_t v : last) EXPECT_EQ(v, 500u);
}
TEST(PoolContract, FaultCodes) {
  EXPECT_EQ(rt::fault_code(rt::kNoFault), GW_OK);
  EXPECT_EQ(rt::fault_code(rt::fault_at(0x1000)), GW_ERROR_ILLEGAL_ADDRESS);
  EXPECT_EQ(rt::fault_code(rt::fault_trap(GW_ERROR_ASSERT)), GW_ERROR_ASSERT);
}
TEST(ArenaContract, AlignmentAndLookup) {
  for (size_t n : {size_t(1), size_t(300), size_t(200000), size_t(5) << 20}) {
    char* p = static_cast<char*>(rt::arena_alloc(n, GW_MEM_ZERO));
    ASSERT_NE(p, nullptr); EXPECT_EQ(uintptr_t(p) % 256, 0u);
    rt::AllocInfo a;
    ASSERT_TRUE(rt::arena_find(uintptr_t(p) + n - 1, &a));
    EXPECT_EQ(a.range.lo, uintptr_t(p)); EXPECT_EQ(a.range.size(), n);
    EXPECT_FALSE(rt::arena_free(p + 1));
    int sum = 0; for (size_t i = 0; i < n; i += 97) sum += p[i];
    EXPECT_EQ(sum, 0);
    EXPECT_FALSE(rt::arena_find(uintptr_t(p) + n, &a));  // an end pointer belongs to nobody
    EXPECT_FALSE(rt::host_writable(a.flags));
    rt::arena_mark(uintptr_t(p) + n / 2, rt::kEscaped);
    ASSERT_TRUE(rt::arena_find(uintptr_t(p), &a));
    EXPECT_TRUE(rt::host_writable(a.flags));
    EXPECT_TRUE(rt::arena_free(p));
  }
}
TEST(ArenaContract, RegistrationsAreCountedAndMerge) {
  std::vector<char> memory(4096);
  char* p = memory.data();
  const uint64_t before = rt::arena_stats().host_allocations;
  EXPECT_EQ(rt::arena_register(p, 1000, GW_MEM_HOST), GW_OK);
  EXPECT_EQ(rt::arena_register(p, 1000, GW_MEM_HOST), GW_OK);
  EXPECT_EQ(rt::arena_register(p + 500, 1000, GW_MEM_HOST), GW_OK);
  EXPECT_EQ(rt::arena_range(uintptr_t(p) + 700), (Range{uintptr_t(p), uintptr_t(p) + 1500}));
  EXPECT_EQ(rt::arena_stats().host_allocations, before + 1);
  EXPECT_EQ(rt::arena_register(p + 800, 100, GW_MEM_DEVICE), GW_ERROR_INVALID_VALUE);
  EXPECT_FALSE(rt::arena_free(p));
  EXPECT_EQ(rt::arena_unregister(p), GW_OK);
  EXPECT_EQ(rt::arena_unregister(p + 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(rt::arena_unregister(p + 500), GW_OK);
  EXPECT_TRUE(rt::arena_range(uintptr_t(p) + 1400).size());  // still the union
  EXPECT_EQ(rt::arena_unregister(p), GW_OK);
  EXPECT_EQ(rt::arena_unregister(p), GW_ERROR_INVALID_VALUE);
  EXPECT_FALSE(rt::arena_range(uintptr_t(p)).size());
}
TEST(LedgerContract, EqualNonzeroVersionsMeanUnchanged) {
  char* p = static_cast<char*>(rt::arena_alloc(1 << 20));
  Range r{uintptr_t(p), uintptr_t(p) + (1 << 20)};
  rt::Ledger& l = rt::Ledger::get();
  l.note_write(r, true);
  uint64_t v = l.version(r);
  if (v) {  // the stub answers 0: unknown
    EXPECT_EQ(l.version(r), v);
    l.note_write({r.lo + 100, r.lo + 104}, false);
    EXPECT_NE(l.version(r), v);
    EXPECT_EQ(l.version({r.hi - 4096, r.hi}), v);
  }
  rt::arena_free(p);
}
TEST(LedgerContract, UnknownWritesAreCheapAndHostMemoryIsNeverKnown) {
  rt::Ledger& l = rt::Ledger::get();
  char* p = static_cast<char*>(rt::arena_alloc(8192));
  const Range r{uintptr_t(p), uintptr_t(p) + 8192};
  l.note_write(r, true);
  if (!l.version(r)) { rt::arena_free(p); GTEST_SKIP() << "not implemented yet: Ledger"; }
  ASSERT_TRUE(l.idle());
  const uint64_t v = l.version(r);
  l.note_unknown();
  EXPECT_NE(l.version(r), v);
  l.begin_host_write(r);
  EXPECT_EQ(l.version(r), 0u);
  l.note_unknown();
  EXPECT_EQ(l.version(r), 0u);  // the host is still writing
  l.note_write(r, false);
  EXPECT_NE(l.version(r), 0u);
  rt::arena_mark(uintptr_t(p), rt::kEscaped);
  EXPECT_EQ(l.version(r), 0u);
  rt::arena_free(p);
}
TEST(ExecutorContract, InOrderRunsAPlan) {
  gwt::FakePlan f({}, {5, 1, 1}, {4, 1, 1}, [](const GwLaunch* l, WorkerCtx*, uint64_t b, uint64_t e) {
    EXPECT_TRUE(rt::in_region());
    for (; b < e; b++) for (uint32_t t = 0; t < l->threads_per_block; t++) (*static_cast<int* const*>(l->params))[b * l->threads_per_block + t]++;
  });
  int hits[20] = {};
  alignas(64) int* params[16] = {hits};
  rt::LaunchOp op{&f.plan, {}};
  op.launch.params = params;
  op.launch.grid[0] = 5; op.launch.block[0] = 4; op.launch.nblocks = 5; op.launch.threads_per_block = 4;
  auto executor = rt::make_inorder_executor();
  rt::Lead lead;
  EXPECT_EQ(executor->run_now(op, 0, lead.slot()), rt::kNoFault);
  for (int h : hits) EXPECT_EQ(h, 1);
}
TEST(DeviceContract, CopiesInOrder) {
  auto& d = rt::Device::get();
  int a = 1, b = 2, c = 3;
  gwResult r = d.copy(&b, &a, 4, 0, rt::CopyMode::Async);
  GW_SKIP_IF_STUB(r);
  EXPECT_EQ(d.copy(&c, &b, 4, 0, rt::CopyMode::Async), GW_OK);
  EXPECT_EQ(d.sync(0), GW_OK);
  EXPECT_EQ(c, 1);
}
TEST(DeviceContract, UnknownHostMemoryIsNotTouchedAfterTheCall) {
  auto& d = rt::Device::get();
  int* p = static_cast<int*>(rt::arena_alloc(4096, GW_MEM_ZERO));
  std::vector<int> src(1024, 7), dst(1024, 0);
  const gwResult r = d.copy(p, src.data(), 4096, 0, rt::CopyMode::Async);
  if (r == GW_ERROR_NOT_IMPLEMENTED) rt::arena_free(p);
  GW_SKIP_IF_STUB(r);
  std::fill(src.begin(), src.end(), 8);
  EXPECT_EQ(d.copy(dst.data(), p, 4096, 0, rt::CopyMode::Async), GW_OK);
  EXPECT_EQ(dst, std::vector<int>(1024, 7));  // written before the call returned
  EXPECT_EQ(d.free_async(p, 0), GW_OK);
}
// Deferred work is led by whoever is free: the waiting host thread or a pool thread. Library code must find the right buffers either way.
TEST(DeviceContract, NativeOperationsUseTheLeadersSlot) {
  auto& d = rt::Device::get();
  static std::atomic<int> good;
  good = 0;
  for (int i = 0; i < 50; i++) {
    const gwResult r = d.native([](void*) {
      const uint32_t slot = rt::current_slot();
      uint32_t* scratch = reinterpret_cast<uint32_t*>(rt::worker_ctx(slot).scratch);
      std::fill_n(scratch, 1000, 12345u);
      rt::parallel_for(64, 1, [](void*, uint32_t, uint32_t, uint32_t s) {
        EXPECT_EQ(s, rt::current_slot());
        std::fill_n(reinterpret_cast<uint32_t*>(rt::worker_ctx(s).scratch) + 1000, 1000, s);
      }, nullptr);
      good += slot == rt::current_slot() && std::all_of(scratch, scratch + 1000, [](uint32_t v) { return v == 12345; });
      return GW_OK;
    }, nullptr, 0, nullptr, 0, 0);
    GW_SKIP_IF_STUB(r);
    if (i % 10 == 9) std::this_thread::sleep_for(std::chrono::milliseconds(3));  // long enough for a pool thread to start the work
  }
  EXPECT_EQ(d.sync_all(), GW_OK);
  EXPECT_EQ(good.load(), 50);
}
// The function runs without any engine lock: another thread may submit, and may hold a lock that the function wants.
TEST(DeviceContract, HostFunctionsHoldNoLock) {
  auto& d = rt::Device::get();
  static std::mutex user;
  static std::atomic<bool> ran;
  ran = false;
  std::unique_lock lock(user);
  const gwResult r = d.host_fn([](void*) { std::lock_guard g(user); EXPECT_FALSE(rt::api_permitted()); ran = true; }, nullptr, 0);
  GW_SKIP_IF_STUB(r);
  d.flush();
  int a = 1, b = 0;
  EXPECT_EQ(d.set(&b, 0, 4, 1, 0, false), GW_OK);  // must not wait for `user`
  (void)a;
  lock.unlock();
  EXPECT_EQ(d.sync(0), GW_OK);
  EXPECT_TRUE(ran);
}
TEST(FastPathContract, FallsThroughWithoutPlans) {
  void* args[1] = {nullptr};
  const uint64_t image[2] = {1, 2};
  gw_tls.imm_left = 5;  // even then
  EXPECT_EQ(gw_fast_immediate(&args, {1, 1, 1}, {1, 1, 1}, args), 0);
  EXPECT_EQ(gw_tls.imm_left, 5);
  gw_tls.imm_left = 0;
  EXPECT_EQ(gw_fast_recorded(&args, {1, 1, 1}, {1, 1, 1}, image, 2, nullptr), 0);
  const gwResult r = gw_fast_sync();
  GW_SKIP_IF_STUB(r);
  EXPECT_EQ(r, GW_OK);
}
TEST(TraceContract, CountersAreFoundByName) {
  static rt::Counter c("test.counter");
  c.add(3);
  uint64_t v = 0;
  EXPECT_TRUE(rt::counter_find("test.counter", &v)); EXPECT_EQ(v, 3u);
  EXPECT_FALSE(rt::counter_find("no.such", &v));
}
