// Immediate launches and recorded launches, driven through the same inline code that compiled stubs use.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

#include "base/env.h"
#include "runtime/arena_internal.h"
#include "runtime/fast_paths.h"
#include "runtime/launch_history.h"
#include "runtime/ledger.h"
#include "runtime/stream_handles.h"
#include "runtime/tests/device_fixture.h"
#include "runtime/trace.h"

using namespace gw;
using gwt::DeviceArray;
using gwt::WithExecutor;

namespace {

rt::Device& device() { return rt::Device::get(); }
uint64_t counter(const char* name) {
  uint64_t v = 0;
  rt::counter_find(name, &v);
  return v;
}
template <class Condition> bool eventually(const Condition& holds) {
  for (int i = 0; i < 5000; i++) {
    if (holds()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

// The kernel of the other device tests, together with what a compiler makes of its stub. The address of the object serves as the address of the stub.
struct StubKernel {
  explicit StubKernel(uint32_t blocks) : mix(blocks) {
    mix.fake.variant.inlined = inlined;
    mix.fake.plan.fast.entry = inlined;
  }
  ~StubKernel() { device().forget_kernel_plans(nullptr); }

  static int inlined(void* const* args, const gwFastPlan* plan) {
    const auto& self = *reinterpret_cast<const jit::LaunchPlan*>(plan);
    if (decline) return 0;
    gwt::Mix::Params p{*static_cast<uint32_t* const*>(args[0]), *static_cast<const uint32_t* const*>(args[1]), *static_cast<const uint32_t*>(args[2])};
    GwLaunch l{};
    l.params = &p;
    l.threads_per_block = self.block.x;
    gwt::Mix::code(&l, nullptr, 0, self.grid.x);
    immediate++;
    return 1;
  }
  gwResult operator()(uint32_t* dst, const uint32_t* src, uint32_t add, gwStream s = nullptr) {
    void* args[] = {&dst, &src, &add};
    const uint64_t image[] = {uint64_t(uintptr_t(dst)), uint64_t(uintptr_t(src)), add};
    const Dim3 g = mix.fake.plan.grid, b = mix.fake.plan.block;
    return gw_fast_launch(this, {g.x, g.y, g.z}, {b.x, b.y, b.z}, 0, args, image, 3, s);
  }
  // What the launch does, for the model.
  void apply(std::vector<uint32_t>& dst, const std::vector<uint32_t>& src, uint32_t add) const {
    for (size_t i = 0; i < size_t(mix.fake.plan.grid.x) * 16; i++) dst[i] = dst[i] * 3 + src[i] + add;
  }

  gwt::Mix mix;
  static inline thread_local uint64_t immediate = 0;
  static inline std::atomic<bool> decline{false};
};

struct FakeStream { rt::StreamId id; };

}  // namespace

extern "C" gwResult gwLaunchStub(const void* key, gwDim3, gwDim3, uint32_t, void* const* args, gwStream s) {
  auto* k = static_cast<StubKernel*>(const_cast<void*>(key));
  if (!rt::api_permitted()) return GW_ERROR_NOT_PERMITTED;
  return device().launch_args(&k->mix.fake.plan, k->mix.fake.plan.grid, args, s ? reinterpret_cast<FakeStream*>(s)->id : 0, 0, key);
}

namespace {

// ---- the detector ------------------------------------------------------------------------------------------------------------

rt::SeenLaunch launch(uint32_t kernel, std::initializer_list<uint64_t> words) {
  static jit::LaunchPlan plans[100];
  rt::SeenLaunch l{};
  l.plan = &plans[kernel];
  l.nwords = uint32_t(words.size());
  std::copy(words.begin(), words.end(), l.words);
  return l;
}

TEST(LaunchHistory, FindsEveryPeriodAfterThreeRounds) {
  for (uint32_t period = 1; period <= rt::LaunchLoop::kMaxPeriod; period++) {
    std::mt19937 rng(period);
    auto at = [&](uint64_t i) { const uint64_t k = i % period, n = i / period; return launch(uint32_t(k), {k * 77 + n * (k % 5), 1000 - n * 8, k ^ 3}); };
    rt::LaunchHistory h;
    for (uint32_t i = 0; i < rng() % 100; i++) h.add(launch(99, {rng()}));
    uint64_t i = 0;
    uint32_t found = 0;
    for (; !found; i++) {
      ASSERT_LT(i, 3 * period);
      found = h.add(at(i));
    }
    EXPECT_EQ(i, 3 * period);
    ASSERT_EQ(found, period);
    EXPECT_EQ(h.regular(period), 3 * period);
    auto p = std::make_unique<rt::LaunchPattern>();
    h.predict(period, p.get());
    for (uint64_t k = 0; k < 3 * period; k++) ASSERT_TRUE(p->matches(k, at(i + k)));
    EXPECT_FALSE(p->matches(1, at(i + 1 + period)) && period > 1);
    // From an arbitrary earlier launch on.
    const uint64_t back = rng() % (3 * period + 1);
    p->rewind(back);
    for (uint64_t k = 0; k < 3 * period; k++) ASSERT_TRUE(p->matches(k, at(i - back + k))) << period << " " << back << " " << k;
  }
}
TEST(LaunchHistory, NoiseHasNoPeriod) {
  std::mt19937 rng(5);
  rt::LaunchHistory h;
  for (int i = 0; i < 3000; i++) ASSERT_EQ(h.add(launch(rng() % 3, {rng(), 5})), 0u);
}

// ---- immediate mode ------------------------------------------------------------------------------------------------------------

struct Immediate : ::testing::Test {
  // After a launch that wanted company, a thread gets no grants for a while. Earlier tests may have left it in that state.
  void SetUp() override {
    StubKernel k(1);
    DeviceArray a(16), b(16);
    for (int i = 0; i < 200; i++) k(a.p, b.p, 1);
  }
  WithExecutor with;
};

TEST_F(Immediate, ShortLaunchesStopAsking) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  std::vector<uint32_t> ma(16), mb(16);
  StubKernel::immediate = 0;
  for (uint32_t i = 0; i < 1000; i++) {
    ASSERT_EQ(k(a.p, b.p, i), GW_OK);
    k.apply(ma, mb, i);
    if (i % 3 == 0) {
      ASSERT_EQ(gw_fast_sync(), GW_OK);
    }
    if (i % 100 == 0) {              // an operation that knows nothing of the launches
      device().copy(b.p, a.p, 64, 0, rt::CopyMode::Async);
      mb = ma;
    }
    ASSERT_EQ(a.p[7], ma[7]) << "an immediate launch has completed when it returns";
  }
  EXPECT_GT(StubKernel::immediate, 900u);
}

TEST_F(Immediate, EntriesMayDecline) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  StubKernel::decline = true;
  for (int i = 0; i < 100; i++) ASSERT_EQ(k(a.p, b.p, 1), GW_OK);
  StubKernel::decline = false;
  device().sync(0);
  uint32_t expected = 0;
  for (int i = 0; i < 100; i++) expected = expected * 3 + 1;
  EXPECT_EQ(a.p[0], expected);
}

TEST_F(Immediate, EndsWhereTheRuntimeKnowsSomething) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  const Range r{uintptr_t(a.p), uintptr_t(a.p) + 64};
  for (int i = 0; i < 10; i++) k(a.p, b.p, 1);
  EXPECT_GT(gw_tls.imm_left, 0);
  // A version changes although the launch told nobody.
  auto version = [&] { device().host_access(r, GW_READ); const rt::Lead lead; return rt::Ledger::get().version(r); };
  const uint64_t v = version();
  EXPECT_EQ(gw_tls.imm_left, 0) << "the call ends the grant";
  k(a.p, b.p, 1);
  const uint64_t w = version();
  EXPECT_NE(v, w);
  k(a.p, b.p, 1);
  ASSERT_GT(gw_tls.imm_left, 0);
  const uint64_t before = StubKernel::immediate;
  k(a.p, b.p, 1);
  EXPECT_EQ(StubKernel::immediate, before + 1);
  EXPECT_NE(version(), w);
  // The executor has learnt something from the launch: from now on it has to see all of them.
  with.control.learns = true;
  k(a.p, b.p, 1);
  EXPECT_EQ(gw_tls.imm_left, 0);
  with.control.learns = false;
  k(a.p, b.p, 1);
  EXPECT_GT(gw_tls.imm_left, 0);
}

TEST_F(Immediate, NotInsideCallbacks) {
  static StubKernel* k;
  StubKernel kernel(1);
  k = &kernel;
  static DeviceArray* a;
  DeviceArray x(16), zero(16);
  a = &x;
  for (int i = 0; i < 10; i++) kernel(x.p, zero.p, 1);
  ASSERT_GT(gw_tls.imm_left, 0);
  static std::atomic<int> refused;
  refused = 0;
  const uint32_t before = x.p[0];
  rt::parallel_for(1, 1, [](void*, uint32_t, uint32_t, uint32_t) { refused += (*k)(a->p, a->p, 1) == GW_ERROR_NOT_PERMITTED; }, nullptr);
  for (int i = 0; i < 10; i++) kernel(x.p, zero.p, 0);
  device().native([](void*) { refused += (*k)(a->p, a->p, 1) == GW_ERROR_NOT_PERMITTED; return GW_OK; }, nullptr, 0, nullptr, 0, 0);
  device().sync(0);
  device().host_fn([](void*) { refused += (*k)(a->p, a->p, 1) == GW_ERROR_NOT_PERMITTED; }, nullptr, 0);
  device().sync(0);
  EXPECT_EQ(refused, 3);
  uint32_t expected = before;
  for (int i = 0; i < 10; i++) expected *= 3;
  EXPECT_EQ(x.p[0], expected);
}

TEST_F(Immediate, MovesFromThreadToThread) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  uint32_t model = 0;
  auto burst = [&](int n) {
    StubKernel::immediate = 0;
    for (int i = 0; i < n; i++) {
      k(a.p, b.p, uint32_t(i));
      model = model * 3 + uint32_t(i);
      EXPECT_EQ(a.p[0], model);
    }
    return StubKernel::immediate;
  };
  EXPECT_GT(burst(1000), 900u);
  uint64_t in_thread = 0;
  std::thread([&] {
    EXPECT_LT(burst(500), 100u) << "not while the other thread may still have a grant";
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    in_thread = burst(20000);        // the main thread sleeps in join()
  }).join();
  EXPECT_GT(in_thread, 10000u);
  std::this_thread::sleep_for(std::chrono::milliseconds(30));
  EXPECT_GT(burst(20000), 10000u) << "the other thread has ended";
}

// ---- recording ---------------------------------------------------------------------------------------------------------------------

struct Recording : ::testing::Test {
  void SetUp() override {
    if (rt::num_slots() < 2) GTEST_SKIP() << "nothing is recorded with one slot";
    with.control.company = with.control.more = true;
  }
  WithExecutor with;
};

TEST_F(Recording, LoopsAreRecordedAndRunInOrder) {
  StubKernel k(2), m(1);
  DeviceArray a(4096), b(4096);
  std::vector<uint32_t> ma(4096), mb(4096);
  const uint64_t before = counter("launches.recorded");
  for (int epoch = 0; epoch < 20; epoch++) {
    for (uint32_t i = 0; i < 100; i++) {  // period 3; parameters advance by different strides
      k(a.p, b.p, i);
      m(b.p + i * 32, a.p, 7);
      k(b.p, a.p, i * 5);
      k.apply(ma, mb, i);
      for (size_t x = 0; x < 16; x++) mb[i * 32 + x] = mb[i * 32 + x] * 3 + ma[x] + 7;
      k.apply(mb, ma, i * 5);
    }
    ASSERT_EQ(gw_fast_sync(), GW_OK);
    ASSERT_TRUE(std::equal(ma.begin(), ma.end(), a.p)) << epoch;
    ASSERT_TRUE(std::equal(mb.begin(), mb.end(), b.p)) << epoch;
  }
  EXPECT_GT(counter("launches.recorded") - before, 20 * 300 * 9 / 10) << "loops that come back are recognised by their first launch";
}

TEST_F(Recording, RecordedLaunchesStartWithoutAnotherCall) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  for (int round = 0; round < 10; round++) {
    device().set(a.p, 0, 4, 16, 0, true);
    uint32_t expected = 0;
    for (uint32_t i = 0; i < 50; i++) {
      k(a.p, b.p, i);
      expected = expected * 3 + i;
    }
    EXPECT_TRUE(eventually([&] { return __atomic_load_n(a.p, __ATOMIC_RELAXED) == expected; })) << round;
    if (round % 2) std::this_thread::sleep_for(std::chrono::milliseconds(20));  // the watching worker goes to sleep
  }
}

TEST_F(Recording, EpochsCountRecordedLaunches) {
  StubKernel k(1);
  DeviceArray a(16), b(16);
  FakeStream s;
  ASSERT_EQ(device().stream_create(&s.id), GW_OK);
  rt::bind_stream_handle(s.id, reinterpret_cast<gwStream>(&s));
  const uint64_t before = counter("launches.recorded");
  uint64_t submitted, completed;
  for (uint32_t i = 0; i < 500; i++) {
    device().stream_epoch(s.id, &submitted, &completed);
    ASSERT_EQ(submitted, i);
    ASSERT_LE(completed, submitted);
    k(a.p, b.p, i, reinterpret_cast<gwStream>(&s));
  }
  EXPECT_GT(counter("launches.recorded") + gw_recording, before);
  EXPECT_EQ(device().sync(s.id), GW_OK);
  device().stream_epoch(s.id, &submitted, &completed);
  EXPECT_EQ(submitted, 500u);
  EXPECT_EQ(completed, 500u);
  EXPECT_EQ(device().stream_destroy(s.id), GW_OK);
  rt::bind_stream_handle(s.id, nullptr);
}

TEST_F(Recording, SurvivesErrorsThreadsAndForgottenKernels) {
  auto k = std::make_unique<StubKernel>(1);
  DeviceArray a(16), b(16);
  // A pointer that runs out of the address space.
  for (uint64_t i = 0; i < 40; i++) (*k)(reinterpret_cast<uint32_t*>(uintptr_t(a.p) - (i >= 20 ? uintptr_t(a.p) - 64 : 0)), b.p, 1);
  EXPECT_EQ(device().sync(0), GW_ERROR_ILLEGAL_ADDRESS);
  device().reset_errors();
  // A thread that ends in the middle of a recording.
  device().set(a.p, 0, 4, 16, 0, true);
  uint32_t expected = 0;
  std::thread([&] { for (uint32_t i = 0; i < 100; i++) (*k)(a.p, b.p, i), expected = expected * 3 + i; }).join();
  EXPECT_EQ(device().sync(0), GW_OK);
  EXPECT_EQ(a.p[0], expected);
  // A kernel that is destroyed in the middle of a recording.
  for (uint32_t i = 0; i < 100; i++) (*k)(a.p, b.p, i), expected = expected * 3 + i;
  k.reset();
  EXPECT_EQ(a.p[0], expected);
  auto other = std::make_unique<StubKernel>(1);
  for (uint32_t i = 100; i < 200; i++) (*other)(a.p, b.p, i), expected = expected * 3 + i;
  EXPECT_EQ(device().sync(0), GW_OK);
  EXPECT_EQ(a.p[0], expected);
}

TEST_F(Recording, LazySyncsDoNotEndIt) {
  config_for_tests().lazy_sync = true;
  StubKernel k(1);
  DeviceArray a(16), b(16), pinned(16, GW_MEM_HOST);
  const uint64_t before = counter("launches.recorded");
  uint32_t expected = 0;
  for (uint32_t i = 0; i < 2000; i++) {
    ASSERT_EQ(k(a.p, b.p, i), GW_OK);
    expected = expected * 3 + i;
    if (i % 500 == 499) {            // now a sync does have something to show
      device().copy(pinned.p, a.p, 64, 0, rt::CopyMode::Async);
      ASSERT_EQ(gw_fast_sync(), GW_OK);
      ASSERT_EQ(pinned.p[5], expected);
    }
    ASSERT_EQ(gw_fast_sync(), GW_OK);
  }
  EXPECT_GT(counter("launches.recorded") - before, 1500u);
  // Another thread submits something that a sync has to wait for.
  for (uint32_t i = 0; i < 100; i++) k(a.p, b.p, i), expected = expected * 3 + i, gw_fast_sync();
  std::thread([&] { device().copy(pinned.p, a.p, 64, 0, rt::CopyMode::Async); }).join();
  EXPECT_EQ(gw_fast_sync(), GW_OK);
  EXPECT_EQ(pinned.p[5], expected);
  config_for_tests().lazy_sync = false;
}

// ---- everything at once --------------------------------------------------------------------------------------------------------------

// Random loops, copies and syncs. All threads work on the same arrays: a mutex decides who submits next, nobody waits for results. The launches do not commute, so
// the end result is right only if every launch, immediate, recorded, deferred or direct, took effect in the order in which the mutex was held.
// lazy: with GW_LAZY_SYNC=1 a sync shows only the third array, which is pinned.
void random_programs(uint32_t num_threads, uint32_t rounds, bool lazy = false) {
  WithExecutor with;
  config_for_tests().lazy_sync = lazy;
  with.control.est_ns = 1000;
  constexpr size_t kWords = 2048;
  StubKernel kernels[4] = {StubKernel(1), StubKernel(1), StubKernel(2), StubKernel(3)};
  DeviceArray arrays[3] = {DeviceArray(kWords), DeviceArray(kWords), DeviceArray(kWords, lazy ? GW_MEM_HOST : 0)};
  std::vector<uint32_t> model[3] = {std::vector<uint32_t>(kWords), std::vector<uint32_t>(kWords), std::vector<uint32_t>(kWords)};
  std::mutex turn;
  auto host = [&](uint32_t seed) {
    std::mt19937 rng(seed);
    struct Step { uint32_t kernel, dst, src, at, at_stride, add, add_stride; };
    for (uint32_t round = 0; round < rounds; round++) {
      std::vector<Step> body(1 + rng() % (rng() % 4 ? 4 : 20));
      for (Step& s : body) s = {uint32_t(rng() % 4), uint32_t(rng() % 3), 0, uint32_t(rng() % 100), uint32_t(rng() % 3) * 16, uint32_t(rng()), uint32_t(rng() % 3)};
      for (Step& s : body) s.src = (s.dst + 1 + rng() % 2) % 3;
      const uint32_t iterations = 1 + rng() % 40, epochs = 1 + rng() % 3;
      const bool alone = rng() % 2;  // keeps its turn for the whole loop
      std::unique_lock hold(turn);
      if (rng() % 2) with.control.company = rng() % 3 != 0;
      if (rng() % 2) with.control.more = rng() % 2 != 0;
      for (uint32_t epoch = 0; epoch < epochs; epoch++) {
        for (uint32_t i = 0; i < iterations; i++) {
          for (const Step& s : body) {
            const uint32_t at = s.at + s.at_stride * (i % 50), add = s.add + s.add_stride * i;
            ASSERT_EQ(kernels[s.kernel](arrays[s.dst].p + at, arrays[s.src].p + 7, add), GW_OK);
            const uint32_t n = kernels[s.kernel].mix.fake.plan.grid.x * 16;
            for (uint32_t x = 0; x < n; x++) model[s.dst][at + x] = model[s.dst][at + x] * 3 + model[s.src][7 + x] + add;
          }
          if (!alone && rng() % 16 == 0) {
            hold.unlock();
            if (rng() % 4 == 0) std::this_thread::yield();
            hold.lock();
          }
          if (rng() % 64 == 0) {
            device().copy(arrays[0].p, arrays[1].p, kWords * 4, 0, rt::CopyMode::Async);
            model[0] = model[1];
          }
        }
        if (rng() % 4 == 0) {
          ASSERT_EQ(gw_fast_sync(), GW_OK);
          for (int i = lazy ? 2 : 0; i < 3; i++) ASSERT_TRUE(std::equal(model[i].begin(), model[i].end(), arrays[i].p)) << "array " << i << ", round " << round << ", seed " << seed;
        }
      }
    }
  };
  std::vector<std::thread> threads;
  for (uint32_t t = 0; t < num_threads; t++) threads.emplace_back(host, t + 1);
  for (auto& t : threads) t.join();
  EXPECT_EQ(device().host_access({}, GW_READ), GW_OK);
  for (int i = 0; i < 3; i++) EXPECT_TRUE(std::equal(model[i].begin(), model[i].end(), arrays[i].p)) << "array " << i;
  config_for_tests().lazy_sync = false;
}
TEST(FastPaths, RandomProgramsOfOneThread) { random_programs(1, 300); }
TEST(FastPaths, RandomProgramsOfThreeThreads) { random_programs(3, 100); }
TEST(FastPaths, RandomProgramsWithLazySyncs) {
  random_programs(1, 200, true);
  random_programs(3, 60, true);
}

}  // namespace
