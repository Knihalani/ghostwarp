// The device: order, deferral, host functions, events, copies, errors.
#include "runtime/device.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "base/env.h"
#include "runtime/ledger.h"
#include "runtime/trace.h"
#include "runtime/tests/device_fixture.h"

using namespace gw;
using gwt::DeviceArray;
using gwt::Mix;
using rt::CopyMode;

namespace {

rt::Device& device() { return rt::Device::get(); }
void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
template <class Condition> bool eventually(const Condition& holds) {
  for (int i = 0; i < 5000; i++) {
    if (holds()) return true;
    sleep_ms(1);
  }
  return false;
}

// Random operations of every kind from several host threads, each on its own memory and streams, against a model that is computed on the spot. The executor changes its
// mind all the time about what to defer.
TEST(Device, RandomProgramsFromSeveralThreads) {
  gwt::WithExecutor with;
  Mix small(4), large(256);
  auto host = [&](uint32_t seed) {
    std::mt19937 rng(seed);
    constexpr size_t kArrays = 4, kWords = 256 * 16;
    std::vector<std::unique_ptr<DeviceArray>> memory;
    std::vector<std::vector<uint32_t>> model(kArrays, std::vector<uint32_t>(kWords, 0));
    for (size_t i = 0; i < kArrays; i++) memory.push_back(std::make_unique<DeviceArray>(kWords, i == 3 ? GW_MEM_HOST : 0));
    std::vector<rt::StreamId> streams = {0};
    for (int i = 0; i < 2; i++) {
      rt::StreamId s;
      ASSERT_EQ(device().stream_create(&s), GW_OK);
      streams.push_back(s);
    }
    std::deque<std::vector<uint32_t>> natives;  // keeps what native operations and host functions point to
    std::atomic<uint32_t> host_calls{0};
    uint32_t host_calls_expected = 0;
    for (int round = 0; round < 1200; round++) {
      if (rng() % 64 == 0) with.control.company = rng() % 3 != 0;
      if (rng() % 64 == 0) with.control.more = rng() % 2 != 0;
      const rt::StreamId s = streams[rng() % streams.size()];
      const size_t a = rng() % kArrays, b = (a + 1 + rng() % (kArrays - 1)) % kArrays;
      uint32_t *pa = memory[a]->p, *pb = memory[b]->p;
      const size_t at = rng() % kWords, n = 1 + rng() % (kWords - at);
      switch (rng() % 14) {
        case 0: case 1: case 2: case 3: case 4: {
          Mix& k = rng() % 4 ? small : large;
          const uint32_t add = rng();
          ASSERT_EQ(k.launch(pa, pb, add, s), GW_OK);
          for (size_t i = 0; i < k.fake.plan.grid.x * 16; i++) model[a][i] = model[a][i] * 3 + model[b][i] + add;
          break;
        }
        case 5: {
          const uint32_t v = rng();
          ASSERT_EQ(device().set(pa + at, v, 4, n, s, rng() % 8 == 0), GW_OK);
          std::fill_n(model[a].begin() + ptrdiff_t(at), n, v);
          break;
        }
        case 6:
          ASSERT_EQ(device().copy(pa + at, pb + at, n * 4, s, rng() % 8 ? CopyMode::Async : CopyMode::Blocking), GW_OK);
          std::copy_n(model[b].begin() + ptrdiff_t(at), n, model[a].begin() + ptrdiff_t(at));
          break;
        case 7: case 8: {            // from memory that nobody knows and that changes right after the call
          std::vector<uint32_t> source(n);
          for (auto& x : source) x = rng();
          ASSERT_EQ(device().copy(pa + at, source.data(), n * 4, s, rng() % 2 ? CopyMode::Async : CopyMode::HostSource), GW_OK);
          std::copy_n(source.begin(), n, model[a].begin() + ptrdiff_t(at));
          std::fill(source.begin(), source.end(), 0xdeadbeef);
          break;
        }
        case 9: {                    // rows of a matrix
          const size_t width = 1 + rng() % 60, height = 1 + rng() % 20;
          ASSERT_EQ(device().copy2d(pa, 64 * 4, pb + 7, 80 * 4, width * 4, height, s, CopyMode::Async), GW_OK);
          for (size_t y = 0; y < height; y++) std::copy_n(model[b].begin() + ptrdiff_t(7 + y * 80), width, model[a].begin() + ptrdiff_t(y * 64));
          break;
        }
        case 10: {                   // to unknown memory: the bytes are there when the call returns
          std::vector<uint32_t> out(n, 1);
          ASSERT_EQ(device().copy(out.data(), pa + at, n * 4, s, CopyMode::Async), GW_OK);
          ASSERT_TRUE(std::equal(out.begin(), out.end(), model[a].begin() + ptrdiff_t(at))) << "round " << round << " seed " << seed;
          break;
        }
        case 11: {
          struct Ctx { uint32_t* p; size_t n; } ctx{pa + at, n};
          const gwSpan span{pa + at, n * 4, GW_READ_WRITE};
          ASSERT_EQ(device().native([](void* c) {
            const Ctx& x = *static_cast<Ctx*>(c);
            for (size_t i = 0; i < x.n; i++) x.p[i] ^= 0x55;
            return GW_OK;
          }, &ctx, sizeof ctx, &span, 1, s), GW_OK);
          for (size_t i = at; i < at + n; i++) model[a][i] ^= 0x55;
          break;
        }
        case 12:
          if (rng() % 4) break;
          host_calls_expected++;
          ASSERT_EQ(device().host_fn([](void* p) { ++*static_cast<std::atomic<uint32_t>*>(p); }, &host_calls, s), GW_OK);
          break;
        case 13:                     // replace the array: free, allocate
          if (rng() % 4) {
            ASSERT_EQ(rng() % 2 ? device().sync(s) : device().sync_all(), GW_OK);
            break;
          }
          memory[a] = std::make_unique<DeviceArray>(kWords, a == 3 ? GW_MEM_HOST : 0);
          std::fill(model[a].begin(), model[a].end(), 0);
          break;
      }
    }
    ASSERT_EQ(device().sync_all(), GW_OK);
    EXPECT_EQ(host_calls, host_calls_expected);
    for (size_t i = 0; i < kArrays; i++) ASSERT_TRUE(std::equal(model[i].begin(), model[i].end(), memory[i]->p)) << "array " << i << " seed " << seed;
    for (rt::StreamId s : streams) if (s) EXPECT_EQ(device().stream_destroy(s), GW_OK);
  };
  std::vector<std::thread> threads;
  for (uint32_t t = 0; t < 3; t++) threads.emplace_back(host, t + 1);
  for (auto& t : threads) t.join();
  EXPECT_GT(with.control.drained.load(), 0u);
}

// ---- when work starts ------------------------------------------------------------------------------------------------------------

TEST(Device, DeferredWorkIsRunTogetherAtTheSync) {
  if (rt::num_slots() < 2) GTEST_SKIP() << "nothing is deferred with one slot";
  gwt::WithExecutor with;
  with.control.company = with.control.more = true;
  Mix k(4);
  DeviceArray a(64), b(64);
  uint64_t largest = 0;
  for (int attempt = 0; attempt < 50 && largest < 20; attempt++) {  // under load the 2 ms may pass between two launches
    for (uint32_t i = 0; i < 20; i++) k.launch(a.p, b.p, i);
    EXPECT_EQ(device().sync(0), GW_OK);
    largest = with.control.largest_window;
  }
  EXPECT_EQ(largest, 20u);
}

TEST(Device, DeferredWorkStartsWithoutAnotherCall) {
  gwt::WithExecutor with;
  with.control.company = with.control.more = true;
  Mix k(1);
  DeviceArray a(16), b(16);
  for (int i = 0; i < 20; i++) {
    if (i % 5 == 4) sleep_ms(5);     // let the workers fall asleep
    const uint64_t before = with.control.direct + with.control.drained;
    k.launch(a.p, b.p, 1);
    EXPECT_TRUE(eventually([&] { return with.control.direct + with.control.drained > before; })) << i;
  }
}

// A program that waited for each launch so far, and now runs a loop without any sync: its launches belong together, although no sync has said so yet.
TEST(Device, ALongWindowIsNoticedBeforeItEnds) {
  if (rt::num_slots() < 2) GTEST_SKIP() << "nothing is deferred with one slot";
  gwt::WithExecutor with;
  with.control.company = with.control.more = true;
  Mix k(4);
  DeviceArray a(64), b(64);
  uint64_t largest = 0;
  for (int attempt = 0; attempt < 50 && largest < 10; attempt++) {  // under load the 2 ms may pass between two launches
    for (int i = 0; i < 40; i++) {
      k.launch(a.p, b.p, 1);
      EXPECT_EQ(device().sync(0), GW_OK);
    }
    with.control.largest_window = 0;
    for (uint32_t i = 0; i < 20; i++) k.launch(a.p, b.p, i);
    EXPECT_EQ(device().sync(0), GW_OK);
    largest = with.control.largest_window;
  }
  EXPECT_GE(largest, 10u);
}

TEST(Device, ASyncPerLaunchEndsDeferral) {
  gwt::WithExecutor with;
  with.control.company = true;
  Mix k(1);
  DeviceArray a(16), b(16);
  for (int i = 0; i < 40; i++) {
    k.launch(a.p, b.p, 1);
    device().sync(0);
  }
  const uint64_t before = with.control.direct;
  for (int i = 0; i < 10; i++) {
    k.launch(a.p, b.p, 1);
    device().sync(0);
  }
  EXPECT_EQ(with.control.direct - before, 10u);
}

TEST(Device, LaunchesThatWriteHostMemoryStartAtOnce) {
  gwt::WithExecutor with;
  with.control.company = with.control.more = with.control.writes_host = true;
  Mix k(1);
  DeviceArray a(16, GW_MEM_HOST), b(16);
  k.launch(a.p, b.p, 5);
  EXPECT_TRUE(eventually([&] { return __atomic_load_n(&a.p[0], __ATOMIC_RELAXED) == 5; }));
}

TEST(Device, LazySyncWaitsOnlyForWhatCanBeSeen) {
  gwt::WithExecutor with;
  config_for_tests().lazy_sync = true;
  with.control.company = with.control.more = true;
  Mix k(1);
  DeviceArray a(16), b(16), pinned(16, GW_MEM_HOST);
  uint32_t expected = 0;
  for (uint32_t i = 0; i < 300; i++) {
    ASSERT_EQ(k.launch(a.p, b.p, i), GW_OK);
    expected = expected * 3 + i;
    if (i % 7 == 0) {
      device().copy(pinned.p, a.p, 64, 0, CopyMode::Async);
      ASSERT_EQ(device().sync_all(), GW_OK);
      ASSERT_EQ(pinned.p[3], expected) << "the host can look at pinned memory";
    }
    ASSERT_EQ(device().sync_all(), GW_OK);
  }
  const Range r{uintptr_t(a.p), uintptr_t(a.p) + 64};
  EXPECT_EQ(device().host_access(r, GW_READ), GW_OK);
  EXPECT_EQ(a.p[3], expected);
  config_for_tests().lazy_sync = false;
}

// ---- host functions ----------------------------------------------------------------------------------------------------------------

TEST(Device, HostFunctionsRunInOrder) {
  gwt::WithExecutor with;
  with.control.company = true;
  Mix k(1);
  static DeviceArray* a;
  static std::vector<uint32_t> seen;
  DeviceArray x(16), zero(16);
  a = &x;
  seen.clear();
  for (uint32_t i = 0; i < 100; i++) {
    k.launch(x.p, zero.p, 0);        // x = 3 x
    device().set(x.p, i, 4, 16, 0, false);
    ASSERT_EQ(device().host_fn([](void*) { seen.push_back(a->p[3]); }, nullptr, 0), GW_OK);
    if (i % 17 == 0) device().flush();
  }
  EXPECT_EQ(device().sync(0), GW_OK);
  ASSERT_EQ(seen.size(), 100u);
  for (uint32_t i = 0; i < 100; i++) EXPECT_EQ(seen[i], i);
}

TEST(Device, HostFunctionsRunWithoutAWaitingThread) {
  static std::atomic<int> calls;
  calls = 0;
  for (int i = 0; i < 5; i++) {
    device().host_fn([](void*) { calls++; }, nullptr, 0);
    EXPECT_TRUE(eventually([&] { return calls == i + 1; }));
  }
}

// The classic trap: the function wants a lock (Python's, say) that the submitting thread holds while it submits more, until the log is nearly full.
TEST(Device, SubmittingNeverWaitsForAHostFunction) {
  static std::mutex user;
  static std::atomic<int> calls;
  calls = 0;
  gwt::WithExecutor with;
  Mix k(1);
  DeviceArray a(16), b(16);
  uint32_t source[16] = {1, 2, 3};
  for (int round = 0; round < 5; round++) {
    std::unique_lock lock(user);
    device().host_fn([](void*) { std::lock_guard g(user); calls++; }, nullptr, 0);
    for (int i = 0; i < 200; i++) {
      with.control.company = i % 3 == 0;
      ASSERT_EQ(k.launch(a.p, b.p, 1), GW_OK);
      ASSERT_EQ(device().copy(b.p, source, sizeof source, 0, CopyMode::HostSource), GW_OK);
      ASSERT_EQ(device().set(b.p, 1, 4, 16, 0, false), GW_OK);
      ASSERT_EQ(device().query(0), GW_ERROR_NOT_READY);
      if (i % 50 == 49) device().host_fn([](void*) { std::lock_guard g(user); calls++; }, nullptr, 0);
    }
    EXPECT_EQ(calls, round * 5);
    lock.unlock();
    ASSERT_EQ(device().sync_all(), GW_OK);
    EXPECT_EQ(calls, (round + 1) * 5);
  }
}

TEST(Device, OtherThreadsWaitForAHostFunctionThatRuns) {
  static std::atomic<int> state;
  state = 0;
  device().host_fn([](void*) { state = 1; while (state == 1) std::this_thread::yield(); sleep_ms(3); state = 3; }, nullptr, 0);
  std::vector<std::thread> waiting;
  for (int i = 0; i < 3; i++) waiting.emplace_back([] { EXPECT_EQ(device().sync(0), GW_OK); EXPECT_EQ(state, 3); });
  EXPECT_TRUE(eventually([] { return state == 1; }));
  // Library code of another thread is not held up, because the function does not lead.
  std::atomic<int> n{0};
  rt::parallel_for(10, 1, [](void* c, uint32_t b, uint32_t e, uint32_t) { *static_cast<std::atomic<int>*>(c) += int(e - b); }, &n);
  EXPECT_EQ(n, 10);
  state = 2;
  for (auto& t : waiting) t.join();
}

TEST(Device, EngineCodeMayNotSubmit) {
  static std::atomic<int> refused;
  refused = 0;
  EXPECT_TRUE(rt::api_permitted());
  device().host_fn([](void*) { refused += !rt::api_permitted(); }, nullptr, 0);
  device().native([](void*) { refused += !rt::api_permitted(); return GW_OK; }, nullptr, 0, nullptr, 0, 0);
  device().sync(0);
  rt::parallel_for(1, 1, [](void*, uint32_t, uint32_t, uint32_t) { refused += !rt::api_permitted(); }, nullptr);
  EXPECT_EQ(refused, 3);
  EXPECT_TRUE(rt::api_permitted());
}

// ---- errors --------------------------------------------------------------------------------------------------------------------------

TEST(Device, FaultsAreStickyUntilReset) {
  gwt::WithExecutor with;
  Mix k(4);
  DeviceArray a(64), b(64);
  for (const bool company : {false, true}) {
    with.control.company = with.control.more = company;
    device().set(a.p, 1, 4, 64, 0, true);
    EXPECT_EQ(k.launch(reinterpret_cast<uint32_t*>(64), b.p, 0), GW_OK) << "errors of the execution come later";
    EXPECT_EQ(k.launch(a.p, b.p, 7), GW_OK) << "accepted, but dropped";
    EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
    EXPECT_NE(std::string(error_detail()).find("mix"), std::string::npos) << error_detail();
    EXPECT_EQ(k.launch(a.p, b.p, 7), GW_ERROR_ILLEGAL_ADDRESS);
    EXPECT_EQ(device().copy(a.p, b.p, 4, 0, CopyMode::Async), GW_ERROR_ILLEGAL_ADDRESS);
    EXPECT_EQ(device().sticky_error(), GW_ERROR_ILLEGAL_ADDRESS);
    EXPECT_EQ(a.p[0], 1u);
    EXPECT_EQ(device().reset_errors(), GW_OK);
    EXPECT_EQ(device().sync_all(), GW_OK);
    EXPECT_EQ(k.launch(a.p, b.p, 7), GW_OK);
    EXPECT_EQ(device().sync(0), GW_OK);
    EXPECT_EQ(a.p[0], 10u);
  }
}

TEST(Device, EveryKindOfOperationReportsItsFault) {
  gwt::WithExecutor with;
  DeviceArray a(64);
  void* bad = reinterpret_cast<void*>(4096);
  EXPECT_EQ(device().copy(bad, a.p, 16, 0, CopyMode::Async), GW_ERROR_ILLEGAL_ADDRESS) << "unknown destination: a synchronising call";
  device().reset_errors();
  device().copy(a.p, bad, 16, 0, CopyMode::Async);
  EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
  device().reset_errors();
  EXPECT_EQ(device().set(bad, 1, 4, 100, 0, true), GW_ERROR_ILLEGAL_ADDRESS);
  device().reset_errors();
  device().copy2d(a.p, 8, bad, 8, 4, 2, 0, CopyMode::Async);
  EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
  device().reset_errors();
  device().native([](void*) { return GW_ERROR_CONTRACT; }, nullptr, 0, nullptr, 0, 0);
  EXPECT_EQ(device().sync(0), GW_ERROR_CONTRACT);
  device().reset_errors();
  EXPECT_EQ(device().sync(0), GW_OK);
}

TEST(Device, MemoryIsFreedAndFunctionsRunAfterAnError) {
  gwt::WithExecutor with;
  Mix k(1);
  static std::atomic<int> calls;
  calls = 0;
  DeviceArray b(16);
  k.launch(reinterpret_cast<uint32_t*>(64), b.p, 0);
  EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
  void* p = rt::arena_alloc(1000);
  EXPECT_EQ(device().free_async(p, 0), GW_OK);
  EXPECT_EQ(device().host_fn([](void*) { calls++; }, nullptr, 0), GW_OK);
  EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(rt::arena_range(uintptr_t(p)).size(), 0u);
}

TEST(Device, FreeingTwiceIsAnErrorEvenWhileTheFirstIsPending) {
  static std::atomic<bool> go;
  go = false;
  device().host_fn([](void*) { while (!go) std::this_thread::yield(); }, nullptr, 0);
  void* p = rt::arena_alloc(1000);
  EXPECT_EQ(device().free_async(p, 0), GW_OK);
  EXPECT_EQ(device().free_async(p, 0), GW_ERROR_INVALID_VALUE);
  std::vector<char> pinned(100);
  ASSERT_EQ(rt::arena_register(pinned.data(), 100, GW_MEM_HOST), GW_OK);
  EXPECT_EQ(device().unregister_async(pinned.data(), 0), GW_OK);
  EXPECT_EQ(device().unregister_async(pinned.data(), 0), GW_ERROR_INVALID_VALUE);
  EXPECT_NE(rt::arena_range(uintptr_t(pinned.data())).size(), 0u) << "still registered: work may be using it";
  go = true;
  EXPECT_EQ(device().sync(0), GW_OK);
  EXPECT_EQ(rt::arena_range(uintptr_t(pinned.data())).size(), 0u);
  EXPECT_EQ(rt::arena_range(uintptr_t(p)).size(), 0u);
}

TEST(Device, BadArgumentsAreReportedAtOnce) {
  Mix k(1);
  DeviceArray a(64);
  EXPECT_EQ(k.launch(a.p, a.p, 0, 12345), GW_ERROR_INVALID_HANDLE);
  EXPECT_EQ(device().sync(12345), GW_ERROR_INVALID_HANDLE);
  EXPECT_EQ(device().launch(&k.fake.plan, {1, 1, 1}, a.p, 8, 0, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(device().copy(a.p, a.p + 1, 8, 0, CopyMode::Async), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(device().copy2d(a.p, 32, a.p + 4, 32, 16, 4, 0, CopyMode::Async), GW_OK) << "columns side by side do not overlap";
  EXPECT_EQ(device().copy2d(a.p, 32, a.p + 3, 32, 16, 4, 0, CopyMode::Async), GW_ERROR_INVALID_VALUE);
  int x;
  EXPECT_EQ(device().free_async(&x, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(device().free_async(a.p + 1, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(device().sync(0), GW_OK);
}

// ---- streams and events ----------------------------------------------------------------------------------------------------------------

TEST(Device, EpochsCountOperations) {
  Mix k(1);
  DeviceArray a(16), b(16);
  rt::StreamId s;
  ASSERT_EQ(device().stream_create(&s), GW_OK);
  uint64_t submitted, completed;
  for (uint64_t i = 0; i < 10; i++) {
    device().stream_epoch(s, &submitted, &completed);
    EXPECT_EQ(submitted, i);
    EXPECT_LE(completed, submitted);
    k.launch(a.p, b.p, 1, s);
  }
  device().sync(s);
  device().stream_epoch(s, &submitted, &completed);
  EXPECT_EQ(completed, 10u);
  EXPECT_EQ(device().stream_destroy(s), GW_OK);
  EXPECT_EQ(device().stream_destroy(s), GW_ERROR_INVALID_HANDLE);
  EXPECT_EQ(device().stream_destroy(0), GW_ERROR_INVALID_HANDLE);
}

TEST(Device, EventsFollowTheLog) {
  gwt::WithExecutor with;
  static std::atomic<bool> go;
  go = false;
  gwEvent e, f, untimed;
  ASSERT_EQ(device().event_create(&e, 0), GW_OK);
  ASSERT_EQ(device().event_create(&f, 0), GW_OK);
  ASSERT_EQ(device().event_create(&untimed, GW_EVENT_NO_TIMING), GW_OK);
  uint64_t ns = 0;
  EXPECT_EQ(device().event_query(e), GW_OK) << "never recorded counts as complete";
  EXPECT_EQ(device().event_elapsed_ns(e, f, &ns), GW_ERROR_INVALID_HANDLE);
  EXPECT_EQ(device().event_record(e, 0), GW_OK);
  device().host_fn([](void*) { while (!go) std::this_thread::yield(); }, nullptr, 0);
  EXPECT_EQ(device().event_record(f, 0), GW_OK);
  EXPECT_EQ(device().event_wait(0, f), GW_OK);
  EXPECT_EQ(device().event_sync(e), GW_OK);
  EXPECT_EQ(device().event_query(f), GW_ERROR_NOT_READY);
  EXPECT_EQ(device().event_elapsed_ns(e, f, &ns), GW_ERROR_NOT_READY);
  sleep_ms(2);
  go = true;
  EXPECT_EQ(device().event_sync(f), GW_OK);
  EXPECT_EQ(device().event_query(f), GW_OK);
  EXPECT_EQ(device().event_elapsed_ns(e, f, &ns), GW_OK);
  EXPECT_GE(ns, 1'000'000u);
  EXPECT_EQ(device().event_elapsed_ns(f, e, &ns), GW_ERROR_INVALID_VALUE);
  device().event_record(untimed, 0);
  EXPECT_EQ(device().event_elapsed_ns(e, untimed, &ns), GW_ERROR_INVALID_HANDLE);
  // Destroyed while its record is pending.
  go = false;
  device().host_fn([](void*) { while (!go) std::this_thread::yield(); }, nullptr, 0);
  device().event_record(e, 0);
  for (gwEvent x : {e, f, untimed}) EXPECT_EQ(device().event_destroy(x), GW_OK);
  go = true;
  EXPECT_EQ(device().sync_all(), GW_OK);
}

// ---- copies and the ledger ----------------------------------------------------------------------------------------------------------------

TEST(Device, StagedCopiesSeeWhatPendingWorkWrites) {
  // The source is pinned memory that a pending launch writes: staging it at submission would copy old bytes.
  gwt::WithExecutor with;
  static std::atomic<bool> go;
  go = false;
  Mix k(1);
  DeviceArray pinned(16, GW_MEM_HOST), zero(16), out(16);
  with.control.writes_host = true;
  device().host_fn([](void*) { sleep_ms(3); }, nullptr, 0);
  k.launch(pinned.p, zero.p, 9);
  EXPECT_EQ(device().copy(out.p, pinned.p, 64, 0, CopyMode::HostSource), GW_OK);
  EXPECT_EQ(device().sync(0), GW_OK);
  EXPECT_EQ(out.p[5], 9u);
  // The same for memory that ghostwarp does not know.
  std::vector<uint32_t> foreign(16, 0);
  with.control.writes_host = false;
  device().host_fn([](void*) { sleep_ms(3); }, nullptr, 0);
  k.launch(foreign.data(), zero.p, 11);
  EXPECT_EQ(device().copy(out.p, foreign.data(), 64, 0, CopyMode::Async), GW_OK);
  EXPECT_EQ(device().sync(0), GW_OK);
  EXPECT_EQ(out.p[5], 11u);
}

TEST(Device, LargeCopiesAndFills) {
  for (size_t bytes : {size_t(1), size_t(100), size_t(200000), size_t(9) << 20}) {
    for (size_t shift : {size_t(0), size_t(3)}) {
      auto* a = static_cast<uint8_t*>(rt::arena_alloc(bytes + 64)), *b = static_cast<uint8_t*>(rt::arena_alloc(bytes + 64));
      for (size_t i = 0; i < bytes + 64; i++) a[i] = uint8_t(i * 7 + i / 255);
      device().set(b, 0xEE, 1, bytes + 64, 0, true);
      EXPECT_EQ(device().copy(b + shift, a + 1, bytes, 0, CopyMode::Blocking), GW_OK);
      ASSERT_EQ(std::memcmp(b + shift, a + 1, bytes), 0) << bytes;
      for (size_t i = 0; i < shift; i++) ASSERT_EQ(b[i], 0xEE);
      for (size_t i = bytes + shift; i < bytes + 64; i++) ASSERT_EQ(b[i], 0xEE);
      for (uint32_t w : {1u, 2u, 4u}) {
        const size_t n = bytes / w;
        device().set(b, 0xEE, 1, bytes + 64, 0, true);
        EXPECT_EQ(device().set(b + 4 * shift, 0xA1B2C3D4, w, n, 0, true), GW_OK);
        const uint32_t v = 0xA1B2C3D4;
        for (size_t i = 0; i < n; i++) ASSERT_EQ(std::memcmp(b + 4 * shift + i * w, &v, w), 0) << bytes << " " << w << " " << i;
        for (size_t i = 4 * shift + n * w; i < bytes + 64; i++) ASSERT_EQ(b[i], 0xEE);
      }
      device().free_async(a, 0);
      device().free_async(b, 0);
    }
  }
}

TEST(Device, OperationsChangeVersions) {
  gwt::WithExecutor with;
  Mix k(1);
  DeviceArray a(16), b(16);
  const Range r{uintptr_t(a.p), uintptr_t(a.p) + 64};
  auto version = [&] { device().sync(0); const rt::Lead lead; return rt::Ledger::get().version(r); };
  uint64_t v = version();
  EXPECT_NE(v, 0u);
  EXPECT_EQ(version(), v);
  k.launch(a.p, b.p, 1);
  EXPECT_NE(version(), v);
  v = version();
  device().set(a.p, 1, 4, 1, 0, false);
  EXPECT_NE(version(), v);
  v = version();
  device().copy(b.p, a.p, 64, 0, CopyMode::Async);
  EXPECT_EQ(version(), v) << "reading changes nothing";
  EXPECT_EQ(device().host_access(r, GW_READ), GW_OK);
  EXPECT_EQ(version(), v);
  EXPECT_EQ(device().host_access(r, GW_READ_WRITE), GW_OK);
  EXPECT_EQ(version(), 0u);
  device().copy(b.p, a.p, 64, 0, CopyMode::Async);
  EXPECT_NE(version(), 0u);
  EXPECT_EQ(device().host_access(r, GW_READ_WRITE | GW_HOST_KEEP), GW_OK);
  EXPECT_EQ(version(), 0u);
  device().set(a.p, 1, 4, 16, 0, false);
  EXPECT_EQ(version(), 0u) << "for good";
}

TEST(Device, ReportsAreKeptPerStream) {
  gwt::WithExecutor with;
  rt::enable_reports(true);
  Mix k(4);
  DeviceArray a(64), b(64);
  rt::StreamId s;
  device().stream_create(&s);
  gwLaunchReport r;
  EXPECT_FALSE(rt::last_report(s, &r));
  k.launch(a.p, b.p, 1, s);
  device().sync(s);
  ASSERT_TRUE(rt::last_report(s, &r));
  EXPECT_EQ(r.threads, 64u);
  EXPECT_EQ(r.epoch, 1u);
  EXPECT_FALSE(rt::last_report(s + 1000, &r));
  rt::enable_reports(false);
  device().stream_destroy(s);
}

}  // namespace
