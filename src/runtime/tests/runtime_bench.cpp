// What the runtime itself costs, without a compiler: regions, launches on every path, operations, latencies. Not a test. Prints the median and the best of many
// batches in nanoseconds per call. Run it alone: tools/cpu-lock exclusive build/release/src/runtime/runtime_bench
#include <sched.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "base/cpu.h"
#include "runtime/arena.h"
#include "runtime/device.h"
#include "runtime/ledger.h"
#include "runtime/pool.h"
#include "support/fake_plan.h"

using namespace gw;

namespace {

// fn() does `calls` calls. Batches are repeated for about 30 ms.
template <class Fn> void measure(const char* what, uint32_t calls, const Fn& fn) {
  std::vector<double> ns;
  for (int i = 0; i < 20; i++) fn();
  for (const uint64_t start = now_ns(); now_ns() - start < 30'000'000 || ns.size() < 11;) {
    const uint64_t t0 = tsc();
    fn();
    ns.push_back(tsc_to_ns(tsc() - t0) / calls);
  }
  std::sort(ns.begin(), ns.end());
  std::printf("%-58s %10.2f median %10.2f best   (%zu batches)\n", what, ns[ns.size() / 2], ns[0], ns.size());
}

// The kernel a[0..16) += 1 with an inline entry, launched like a compiled stub does it.
KernelInfo increment_info() {
  KernelInfo k;
  k.name = "increment";
  k.params = {{0, 8, 8, ParamKind::Pointer}};
  k.slots = {{Slot::Param, ParamKind::Pointer, 8, 0, 0}};
  k.param_bytes = 8;
  return k;
}
void increment_blocks(const GwLaunch* l, WorkerCtx*, uint64_t b, uint64_t e) {
  uint32_t* p = *static_cast<uint32_t* const*>(l->params);
  for (uint64_t i = b * l->threads_per_block; i < e * l->threads_per_block; i++) p[i]++;
}
int increment_inline(void* const* args, const gwFastPlan*) {
  uint32_t* p = *static_cast<uint32_t* const*>(args[0]);
  for (int i = 0; i < 16; i++) p[i]++;
  return 1;
}

// Admits launches the way the planner would. Loops are "run" by doing nothing, so that only the recording is measured.
struct BenchExecutor final : rt::Executor {
  static inline bool company = false;
  std::unique_ptr<rt::Executor> plain = rt::make_inorder_executor();
  void drain(rt::OpLog& log, uint64_t until, uint32_t slot) override {
    while (log.head() < until) {
      if (log.at(log.head()).kind == rt::OpKind::LaunchLoop) log.retire_to(log.head() + 1, 0);
      else plain->drain(log, log.head() + 1, slot);
    }
  }
  rt::Fault run_now(const rt::LaunchOp& op, uint32_t, uint32_t slot) override {
    if (rt::Ledger::get().idle()) rt::Ledger::get().note_unknown();
    struct Call { const rt::LaunchOp& op; } call{op};
    return rt::run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t s) {
      const rt::LaunchOp& o = static_cast<Call*>(c)->op;
      o.plan->cls->best.load(std::memory_order_acquire)->blocks(&o.launch, &rt::worker_ctx(s), 0, o.launch.nblocks);
    }, &call);
  }
  rt::Admission admit(const rt::LaunchOp&) override { return {20, true, false, company}; }
  bool wants_more(rt::OpLog&) override { return true; }
};

jit::LaunchPlan* g_plan;
int g_stub;                          // its address is the address of the host stub

__attribute__((noinline)) gwResult stub(uint32_t* p) {
  void* args[] = {&p};
  const uint64_t image[] = {uint64_t(uintptr_t(p))};
  return gw_fast_launch(&g_stub, {1, 1, 1}, {16, 1, 1}, 0, args, image, 1, nullptr);
}

}  // namespace

extern "C" gwResult gwLaunchStub(const void* key, gwDim3, gwDim3, uint32_t, void* const* args, gwStream) {
  return rt::Device::get().launch_args(g_plan, g_plan->grid, args, 0, 0, key);
}

int main() {
  rt::Device& device = rt::Device::get();
  device.set_executor(std::make_unique<BenchExecutor>());
  std::printf("%u slots, TSC %.2f GHz, parallel threshold %.0f ns\n", rt::num_slots(), cpu().tsc_ghz, rt::parallel_threshold_ns());

  std::printf("\nregions\n");
  const auto nothing = [](void*, uint32_t, uint32_t, uint32_t) {};
  const uint32_t n = rt::num_slots();
  measure("empty region, one chunk per slot", 100, [&] { for (int i = 0; i < 100; i++) rt::parallel_for(n, 1, nothing, nullptr); });
  {
    const rt::Lead lead;
    measure("the same inside an rt::Lead", 100, [&] { for (int i = 0; i < 100; i++) rt::parallel_for(n, 1, nothing, nullptr); });
  }
  measure("empty region, 8 chunks per slot", 100, [&] { for (int i = 0; i < 100; i++) rt::parallel_for(8 * n, 1, nothing, nullptr); });
  measure("run_inline", 1000, [&] { for (int i = 0; i < 1000; i++) rt::run_inline(1, nothing, nullptr); });
  measure("team with one barrier", 100, [&] { for (int i = 0; i < 100; i++) rt::run_team(n, [](void*, uint32_t rank, uint32_t, rt::Team& t) { t.wait(rank); }, nullptr); });
  measure("team with 101 barriers, per barrier", 101, [&] { rt::run_team(n, [](void*, uint32_t rank, uint32_t, rt::Team& t) { for (int i = 0; i < 101; i++) t.wait(rank); }, nullptr); });
  {
    std::vector<double> us;
    for (int i = 0; i < 20; i++) {
      std::this_thread::sleep_for(std::chrono::milliseconds(3));
      const uint64_t t0 = tsc();
      rt::parallel_for(n, 1, nothing, nullptr);
      us.push_back(tsc_to_ns(tsc() - t0) / 1000);
    }
    std::sort(us.begin(), us.end());
    std::printf("%-58s %10.2f median %10.2f best   us\n", "empty region with sleeping workers", us[us.size() / 2], us[0]);
  }

  std::printf("\nlaunches of a kernel that increments 16 integers\n");
  gwt::FakePlan fake(increment_info(), {1, 1, 1}, {16, 1, 1}, increment_blocks);
  g_plan = &fake.plan;
  auto* p = static_cast<uint32_t*>(rt::arena_alloc(1 << 20, GW_MEM_ZERO));
  measure("the function itself", 1000, [&] { void* args[] = {&p}; for (int i = 0; i < 1000; i++) { increment_inline(args, nullptr); asm volatile("" ::: "memory"); } });
  measure("launch, slow path, runs at once (gwLaunch)", 100, [&] { for (int i = 0; i < 100; i++) device.launch(g_plan, {1, 1, 1}, &p, 8, 0, 0); });
  fake.variant.inlined = increment_inline;
  fake.plan.fast.entry = increment_inline;
  measure("launch through a stub, immediate", 1000, [&] { for (int i = 0; i < 1000; i++) stub(p); });
  measure("launch through a stub + device sync, immediate", 1000, [&] { for (int i = 0; i < 1000; i++) stub(p), gw_fast_sync(); });
  BenchExecutor::company = true;
  measure("10000 recorded launches + sync, per launch", 10000, [&] { for (int i = 0; i < 10000; i++) stub(p); gw_fast_sync(); });
  measure("50 recorded launches + sync, per launch", 50, [&] { for (int i = 0; i < 50; i++) stub(p); gw_fast_sync(); });
  measure("deferred launches (gwLaunch), 100 + sync, per launch", 100, [&] { for (int i = 0; i < 100; i++) device.launch(g_plan, {1, 1, 1}, &p, 8, 0, 0); device.sync_all(); });
  BenchExecutor::company = false;

  std::printf("\nother operations\n");
  measure("sync with nothing to do", 1000, [&] { for (int i = 0; i < 1000; i++) device.sync_all(); });
  measure("set of 64 bytes", 100, [&] { for (int i = 0; i < 100; i++) device.set(p, 0, 4, 16, 0, false); });
  uint32_t host[16] = {};
  measure("copy of 64 bytes from unknown host memory", 100, [&] { for (int i = 0; i < 100; i++) device.copy(p, host, 64, 0, rt::CopyMode::Async); });
  measure("copy of 64 bytes to unknown host memory", 100, [&] { for (int i = 0; i < 100; i++) device.copy(host, p, 64, 0, rt::CopyMode::Async); });
  measure("allocate and free 4 KB", 100, [&] { for (int i = 0; i < 100; i++) device.free_async(rt::arena_alloc(4096), 0); });
  measure("allocate and free 64 MB", 10, [&] { for (int i = 0; i < 10; i++) device.free_async(rt::arena_alloc(64 << 20), 0); });
  measure("arena_find", 1000, [&] { for (int i = 0; i < 1000; i++) rt::arena_range(uintptr_t(p) + 100); });
  {
    std::atomic<int> calls{0};
    measure("host function + sync", 10, [&] { for (int i = 0; i < 10; i++) device.host_fn([](void* c) { ++*static_cast<std::atomic<int>*>(c); }, &calls, 0), device.sync_all(); });
  }
  gwEvent e;
  device.event_create(&e, 0);
  measure("event record + sync", 100, [&] { for (int i = 0; i < 100; i++) device.event_record(e, 0), device.event_sync(e); });
  device.event_destroy(e);

  std::printf("\ncopies\n");
  for (const size_t bytes : {size_t(64) << 10, size_t(1) << 20, size_t(16) << 20, size_t(128) << 20}) {
    auto* a = static_cast<char*>(rt::arena_alloc(bytes)), *b = static_cast<char*>(rt::arena_alloc(bytes));
    std::memset(a, 1, bytes);
    std::memset(b, 1, bytes);
    const auto rate = [&](const char* what, auto&& fn) {
      double best = 1e30;
      for (int i = 0; i < 9; i++) {
        const uint64_t t0 = tsc();
        fn();
        best = std::min(best, tsc_to_ns(tsc() - t0));
      }
      std::printf("%-20s %8zu KB %10.2f GB/s best of 9\n", what, bytes >> 10, double(bytes) / best);
    };
    rate("copy", [&] { device.copy(b, a, bytes, 0, rt::CopyMode::Blocking); });
    rate("memcpy", [&] { std::memcpy(b, a, bytes); });
    rate("set", [&] { device.set(b, 0, 1, bytes, 0, true); });
    device.free_async(a, 0);
    device.free_async(b, 0);
  }
  device.free_async(p, 0);
  device.sync_all();
  device.set_executor(rt::make_inorder_executor());
}
