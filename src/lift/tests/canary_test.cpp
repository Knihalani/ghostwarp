// The canary has to notice a plan that is wrong, and to leave memory as it was before the launch.
#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <limits>

#include "lift/canary.h"
#include "runtime/ledger.h"
#include "support/fake_plan.h"

namespace {

using namespace gw;

constexpr uint32_t kBlocks = 64, kThreads = 32, kCells = kBlocks * kThreads;

struct Args { const float* in; float* out; };

// out[i] = 2 * in[i]
void doubled(const GwLaunch* launch, WorkerCtx*, uint64_t begin, uint64_t end) {
  Args a;
  std::memcpy(&a, launch->params, sizeof a);
  for (uint64_t i = begin * kThreads; i < end * kThreads; i++) a.out[i] = 2 * a.in[i];
}

class CanaryTest : public testing::Test {
 protected:
  CanaryTest() : in(kCells), out(kCells, -1.0f), args{in.data(), out.data()}, fake(info(), {kBlocks, 1, 1}, {kThreads, 1, 1}, doubled) {
    for (uint32_t i = 0; i < kCells; i++) in[i] = float(i) - 100;
    in[70] = std::numeric_limits<float>::quiet_NaN();
    op.plan = &fake.plan;
    op.launch.params = &args;
    op.launch.plan = &fake.plan;
    op.launch.grid[0] = kBlocks, op.launch.grid[1] = op.launch.grid[2] = 1;
    op.launch.block[0] = kThreads, op.launch.block[1] = op.launch.block[2] = 1;
    op.launch.nblocks = kBlocks;
    op.launch.threads_per_block = kThreads;
    plan.repeatable = true;
    plan.spans = {{0, 0, kCells * 4, false}, {1, 0, kCells * 4, true}};
  }
  static KernelInfo info() {
    KernelInfo k;
    k.name = "doubled";
    k.params = {{0, 8, 8, ParamKind::Pointer}, {8, 8, 8, ParamKind::Pointer}};
    k.param_bytes = 16;
    for (uint16_t i = 0; i < 2; i++) k.slots.push_back({Slot::Param, ParamKind::Pointer, 8, i, k.params[i].offset});
    return k;
  }
  // Runs the canary around `lifted`, which stands for the plan.
  template <class F> bool judged_right(F&& lifted, uint64_t seed, bool undo) {
    const uint64_t slots[2] = {uint64_t(in.data()), uint64_t(out.data())};
    planner::ExecEnv env{0, rt::Ledger::get(), jit::Engine::get(), jit::Tuner::get()};
    lift::Canary canary(plan, slots, op, 1e9);
    EXPECT_TRUE(canary.affordable());
    EXPECT_FALSE(canary.before());
    lifted();
    bool right = false;
    EXPECT_FALSE(canary.check(env, seed, &right));
    if (undo) EXPECT_FALSE(canary.undo());
    return right;
  }
  void compute(float factor) {
    for (uint32_t i = 0; i < kCells; i++) out[i] = factor * in[i];
  }
  std::vector<float> in, out;
  Args args;
  gwt::FakePlan fake;
  rt::LaunchOp op{};
  lift::LiftedPlan plan;
};

TEST_F(CanaryTest, AcceptsTheRightResult) {
  for (uint64_t seed = 0; seed < 8; seed++) EXPECT_TRUE(judged_right([&] { compute(2); }, seed, false));
  EXPECT_EQ(out[5], 2 * in[5]);
}
TEST_F(CanaryTest, NoticesAWrongResultAndPutsMemoryBack) {
  for (uint64_t seed = 0; seed < 8; seed++) {
    EXPECT_FALSE(judged_right([&] { compute(3); }, seed, true));
    for (const float x : out) ASSERT_EQ(x, -1.0f);
  }
}
TEST_F(CanaryTest, NoticesTheLastBit) {
  EXPECT_FALSE(judged_right([&] { compute(std::nextafter(2.0f, 3.0f)); }, 1, true));
}
TEST_F(CanaryTest, ToleratesRoundingIfThePlanUsesAContract) {
  plan.used_contract = GW_CONTRACT_SPECTRAL;
  EXPECT_TRUE(judged_right([&] { compute(std::nextafter(2.0f, 3.0f)); }, 1, true));
  EXPECT_FALSE(judged_right([&] { compute(2.1f); }, 1, true));
}
TEST_F(CanaryTest, KeepsAwayFromLaunchesItCannotRepeat) {
  const uint64_t slots[2] = {uint64_t(in.data()), uint64_t(out.data())};
  plan.repeatable = false;
  EXPECT_FALSE(lift::Canary(plan, slots, op, 1e9).affordable());
  plan.repeatable = true;
  EXPECT_FALSE(lift::Canary(plan, slots, op, 100).affordable());  // copying the result would take longer than the launch
}

}  // namespace
