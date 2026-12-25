// The plain path: how launches are cut, and that every thread runs exactly once whatever the code asks for.
#include <algorithm>
#include <atomic>
#include <mutex>
#include <random>

#include "base/env.h"
#include "jit/engine.h"
#include "planner/plain.h"
#include "runtime/ledger.h"
#include "runtime/pool.h"
#include "support/fake_plan.h"
#include "support/gw_test.h"

using namespace gw;
using planner::Cut;

namespace {

// Kernels that count how often each thread runs. params points to a Record.
struct Record {
  std::vector<std::atomic<uint32_t>> times;  // per block, or per global id for Box entries
  std::mutex mu;
  std::vector<uint64_t> order;               // first block of each call
  std::atomic<uint64_t> most{0};             // threads in the largest call
  explicit Record(size_t n) : times(n) {}
  void call(uint64_t threads) {
    uint64_t m = most.load();
    while (threads > m && !most.compare_exchange_weak(m, threads)) {}
  }
  bool each_once() const { return std::all_of(times.begin(), times.end(), [](const auto& t) { return t.load() == 1; }); }
};
Record* g_record;

void count_blocks(const GwLaunch* l, WorkerCtx*, uint64_t begin, uint64_t end) {
  g_record->call((end - begin) * l->threads_per_block);
  {
    std::lock_guard g(g_record->mu);
    g_record->order.push_back(begin);
  }
  for (uint64_t b = begin; b < end; b++) g_record->times[b]++;
}
void count_box(const GwLaunch* l, WorkerCtx*, const GwBox* b) {
  g_record->call(uint64_t(b->hi[0] - b->lo[0]) * (b->hi[1] - b->lo[1]) * (b->hi[2] - b->lo[2]));
  const uint64_t nx = l->grid[0] * l->block[0], ny = l->grid[1] * l->block[1];
  for (uint64_t z = b->lo[2]; z < b->hi[2]; z++) for (uint64_t y = b->lo[1]; y < b->hi[1]; y++) for (uint64_t x = b->lo[0]; x < b->hi[0]; x++) g_record->times[(z * ny + y) * nx + x]++;
}

GwLaunch record_of(const jit::LaunchPlan& plan, const void* params) {
  GwLaunch l{};
  l.params = params;
  for (int a = 0; a < 3; a++) l.grid[a] = plan.grid[a], l.block[a] = plan.block[a];
  l.nblocks = plan.grid.count();
  l.threads_per_block = uint32_t(plan.block.count());
  l.plan = &plan;
  return l;
}

KernelInfo info() {
  KernelInfo k;
  k.name = "count";
  k.gid_only = true;
  return k;
}

planner::ExecEnv environment() { return {0, rt::Ledger::get(), jit::Engine::get(), jit::Tuner::get()}; }

}  // namespace

TEST(Cut, BoxesCoverEveryThreadOnce) {
  std::mt19937 rng(11);
  int aligned = 0;
  for (int round = 0; round < 3000; round++) {
    const Dim3 grid(1 + rng() % 6, 1 + rng() % 5, 1 + rng() % 3), block(1 + rng() % 40, 1 + rng() % 8, 1 + rng() % 3);
    gwt::FakePlan p(info(), grid, block, count_blocks);
    p.variant.box = count_box;
    jit::CodeTraits t;
    const uint32_t sizes[] = {0, 1, 8, 16, 64, 1000};
    for (uint32_t& c : t.chunk) c = sizes[rng() % 6];
    if (!t.chunk[0] && !t.chunk[1] && !t.chunk[2]) t.chunk[0] = 16;
    t.max_threads_per_call = rng() % 3 ? 0 : 1 + rng() % 300;
    const uint32_t nx = grid.x * block.x;
    analysis::ConcreteFootprint fp;
    fp.known = true;
    analysis::ConcreteAccess w;
    w.mode = analysis::Mode::Write;
    w.gid_affine = w.affine = true;
    w.extra_hi = 4;
    w.base = 0x1000 + 4 * (rng() % 16);
    w.tid_stride[0] = 4;
    w.tid_stride[1] = 4 * int64_t(nx);
    fp.accesses.push_back(w);

    const rt::LaunchOp op{&p.plan, record_of(p.plan, nullptr)};
    const uint32_t slots = 1 + rng() % 8;
    const Cut cut = planner::cut_launch(op, t, true, rng() % 4 ? &fp : nullptr, {0, false}, slots);
    ASSERT_TRUE(cut.boxes);
    std::vector<uint8_t> times(size_t(nx) * grid.y * block.y * grid.z * block.z);
    for (uint32_t c = 0; c < cut.chunks; c++) {
      const GwBox b = cut.box(c);
      uint64_t threads = 1;
      for (int a = 0; a < 3; a++) {
        ASSERT_LT(b.lo[a], b.hi[a]) << "round " << round << " chunk " << c;
        threads *= b.hi[a] - b.lo[a];
      }
      ASSERT_LE(threads, cut.threads_per_chunk);
      if (t.max_threads_per_call) ASSERT_LE(threads, t.max_threads_per_call);
      for (uint64_t z = b.lo[2]; z < b.hi[2]; z++) for (uint64_t y = b.lo[1]; y < b.hi[1]; y++) for (uint64_t x = b.lo[0]; x < b.hi[0]; x++) times[(z * grid.y * block.y + y) * nx + x]++;
      if (cut.shift[0] && b.lo[0] > 0) {
        EXPECT_EQ((w.base + 4 * b.lo[0]) % 64, 0u) << "round " << round;
        aligned++;
      }
    }
    ASSERT_TRUE(std::all_of(times.begin(), times.end(), [](uint8_t n) { return n == 1; })) << "round " << round;
  }
  EXPECT_GT(aligned, 100);
}

TEST(RunLaunch, EveryBlockOnceInCallsOfTheSizeAskedFor) {
  for (uint32_t limit : {0u, 1u, 100u, 5000u}) {
    gwt::FakePlan p(info(), Dim3(37, 11), Dim3(16, 4), count_blocks);
    p.variant.traits.max_threads_per_call = limit;
    Record r(37 * 11);
    g_record = &r;
    planner::ExecEnv env = environment();
    const rt::LaunchOp op{&p.plan, record_of(p.plan, nullptr)};
    ASSERT_EQ(planner::run_launch(op, nullptr, env), rt::kNoFault);
    EXPECT_TRUE(r.each_once()) << limit;
    if (limit) EXPECT_LE(r.most.load(), std::max<uint64_t>(limit, 64)) << limit;  // at least one block at a time
  }
}

TEST(RunLaunch, BoxesOnlyWhenTheCodeAsksForThem) {
  gwt::FakePlan p(info(), Dim3(10, 6), Dim3(32, 8), count_blocks);
  p.variant.box = count_box;
  p.variant.traits.chunk[0] = 64;
  p.variant.traits.chunk[1] = 16;
  p.variant.traits.max_threads_per_call = 700;
  Record r(320 * 48);
  g_record = &r;
  planner::ExecEnv env = environment();
  const rt::LaunchOp op{&p.plan, record_of(p.plan, nullptr)};
  ASSERT_EQ(planner::run_launch(op, nullptr, env), rt::kNoFault);
  EXPECT_TRUE(r.each_once());
  EXPECT_TRUE(r.order.empty()) << "ran blocks";
  EXPECT_LE(r.most.load(), 700u);
}

TEST(RunLaunch, KernelsThatWaitForEachOtherStartInOrderBlockByBlock) {
  KernelInfo k = info();
  k.may_spin = true;
  gwt::FakePlan p(k, Dim3(50), Dim3(8), count_blocks);
  p.variant.box = count_box;                 // must not be used, although the code would like it
  p.variant.traits.chunk[0] = 16;
  Record r(50);
  g_record = &r;
  planner::ExecEnv env = environment();
  const rt::LaunchOp op{&p.plan, record_of(p.plan, nullptr)};
  ASSERT_EQ(planner::run_launch(op, nullptr, env), rt::kNoFault);
  EXPECT_TRUE(r.each_once());
  EXPECT_EQ(r.most.load(), 8u);
  if (rt::num_slots() == 1) EXPECT_TRUE(std::is_sorted(r.order.begin(), r.order.end()));
}

TEST(RunLaunch, NothingToDo) {
  gwt::FakePlan p(info(), Dim3(1), Dim3(1), [](const GwLaunch*, WorkerCtx*, uint64_t, uint64_t) { FAIL() << "nothing should run"; });
  planner::ExecEnv env = environment();
  rt::LaunchOp op{&p.plan, record_of(p.plan, nullptr)};
  op.launch.nblocks = 0;
  EXPECT_EQ(planner::run_launch(op, nullptr, env), rt::kNoFault);
}
