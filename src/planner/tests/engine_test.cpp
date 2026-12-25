// Joint kernels through the real engine: kernels of two programs, one with a module variable, derived, compiled in the background and launched.
#include <llvm/IR/Function.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>

#include <cstring>
#include <vector>

#include "jit/engine.h"
#include "planner/joint_launch.h"
#include "runtime/ledger.h"
#include "support/gw_test.h"
#include "support/reference.h"
#include "support/samples.h"

using namespace gw;

namespace {

uint32_t slot_at(const KernelInfo& k, uint32_t offset) {
  for (size_t s = 0; s < k.slots.size(); s++) if (k.slots[s].source == Slot::Param && k.slots[s].kind == ParamKind::Pointer && k.slots[s].offset == offset) return uint32_t(s);
  ADD_FAILURE() << k.name << " has no pointer at offset " << offset;
  return 0;
}

rt::LaunchOp launch_of(jit::Kernel& k, const void* params, Dim3 grid, Dim3 block) {
  auto plan = k.plan(grid, block, 0, 0);
  EXPECT_TRUE(plan.ok()) << plan.error().detail;
  GwLaunch l;
  l.params = params;
  for (int a = 0; a < 3; a++) l.grid[a] = grid[a], l.block[a] = block[a];
  l.nblocks = grid.count();
  l.threads_per_block = uint32_t(block.count());
  l.plan = plan.ok() ? *plan : nullptr;
  return {plan.ok() ? *plan : nullptr, l};
}

// Is there a back end that starts from IR? The interpreter needs the PTX, which a derived kernel does not have.
bool code_for_derived_kernels() {
  const std::string_view image[] = {gwt::kSaxpyPtx};
  auto program = jit::Program::load(image, {});
  auto kernel = (*program)->kernel("saxpy");
  auto copy = (*kernel)->derive("copy", [](llvm::Module&, llvm::Function&, KernelInfo*) { return GW_OK; });
  if (!copy.ok()) return false;
  gwt::Saxpy s(2, 32);
  auto plan = (*copy)->plan({2, 1, 1}, {32, 1, 1}, 0, 0);
  if (!plan.ok()) return false;
  s.launch.plan = *plan;
  return (*copy)->ensure(**plan, s.launch).ok();
}

}  // namespace

// Two launches with a temporary between them, and what they should do: t[i] = x[i] * 2.5 - 0.75;  y[i] = 3 * t[i] + y[i]   (four roundings)
class JointKernels : public ::testing::Test {
 protected:
  static constexpr int kThreads = 7 * 32, n = kThreads - 5;
  void SetUp() override {
    const std::string_view affine_image[] = {gwt::kAffinePtx}, saxpy_image[] = {gwt::kSaxpyPtx};
    auto first = jit::Program::load(affine_image, {}), second = jit::Program::load(saxpy_image, {});
    ASSERT_TRUE(first.ok()) << first.error().detail;
    ASSERT_TRUE(second.ok()) << second.error().detail;
    programs_ = {*first, *second};
    auto affine = programs_[0]->kernel("affine"), saxpy = programs_[1]->kernel("saxpy");
    ASSERT_TRUE(affine.ok()) << affine.error().detail;
    ASSERT_TRUE(saxpy.ok()) << saxpy.error().detail;

    for (int i = 0; i < kThreads; i++) x.push_back(float(i) * 0.37f), y.push_back(1.0f / float(i + 1));
    t.assign(kThreads, 99.0f);
    want = y;
    for (size_t i = 0; i < n; i++) {
      const volatile float scaled = x[i] * 2.5f;
      const volatile float moved = scaled + -0.75f, product = 3.0f * moved;
      want[i] = product + want[i];
    }
    p1 = {x.data(), t.data(), n, {}};
    p2 = {n, 0, y.data(), t.data(), 3.0f, {}};
    ops[0] = launch_of(**affine, &p1, 7, 32);
    ops[1] = launch_of(**saxpy, &p2, 7, 32);
    ASSERT_TRUE(ops[0].plan && ops[1].plan);
    parts = {{&ops[0], nullptr, *affine}, {&ops[1], nullptr, *saxpy}};
    spec.infos = {ops[0].plan->info, ops[1].plan->info};
    spec.cell_bytes = {4};
    spec.private_slots = {{0, slot_at(*ops[0].plan->info, 8), 0}, {1, slot_at(*ops[1].plan->info, 16), 0}};
  }
  void expect_done() const {
    EXPECT_EQ(y, want);
    EXPECT_EQ(t, std::vector<float>(kThreads, 99.0f)) << "the temporary reached memory";
  }

  std::vector<std::shared_ptr<jit::Program>> programs_;
  std::vector<float> x, y, t, want;
  struct alignas(64) { const float* x; float* y; int32_t n; char tail[108]; } p1;
  struct alignas(64) { int32_t n, pad; float* y; const float* x; float a; char tail[100]; } p2;
  rt::LaunchOp ops[2];
  std::vector<planner::JointPart> parts;
  planner::JointSpec spec;
};

TEST_F(JointKernels, MeanWhatTheirPartsMean) {
  jit::Kernel* const kernels[] = {parts[0].kernel, parts[1].kernel};
  auto joint = planner::joint_kernel(kernels, spec);
  ASSERT_TRUE(joint.ok()) << joint.error().detail;
  EXPECT_EQ(*planner::joint_kernel(kernels, spec), *joint) << "made twice";
  std::string ir;
  ASSERT_EQ((*joint)->with_ir([&](const llvm::Function& f) {
    llvm::raw_string_ostream out(ir);
    f.getParent()->print(out, nullptr);
    return GW_OK;
  }), GW_OK);
  alignas(64) char params[256] = {};
  std::memcpy(params + spec.param_offset(0), &p1, ops[0].plan->info->param_bytes);
  std::memcpy(params + spec.param_offset(1), &p2, ops[1].plan->info->param_bytes);
  GwLaunch l = ops[0].launch;
  l.params = params;
  const float coef[2] = {2.5f, -0.75f};
  const gwt::Symbol symbols[] = {{"coef", coef}};
  gwt::run_reference(ir, (*joint)->info(), l, symbols);
  expect_done();
}

TEST_F(JointKernels, RunAsLaunches) {
  auto joint = std::make_shared<planner::JointLaunch>();
  joint->build(parts, spec);
  planner::JointLaunch::wait_for_builds();
  if (!joint->ready() && !code_for_derived_kernels()) GTEST_SKIP() << "no back end compiles derived kernels yet";
  ASSERT_TRUE(joint->ready()) << "see the log";
  planner::ExecEnv env{0, rt::Ledger::get(), jit::Engine::get(), jit::Tuner::get()};
  ASSERT_EQ(joint->run(parts, env), rt::kNoFault);
  expect_done();
}
