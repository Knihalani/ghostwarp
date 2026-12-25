#include "planner/joint_launch.h"

#include <algorithm>
#include <cstring>

#include "base/env.h"
#include "jit/engine.h"
#include "planner/distance.h"
#include "planner/planner.h"
#include "planner/window.h"
#include "runtime/trace.h"

namespace gw::planner {
namespace {

using analysis::ConcreteAccess;

std::atomic<int> g_building{0};
rt::Counter g_built("fuse.joint_kernels");
rt::Counter g_joint_runs("fuse.joint_launches");

// Every thread touches one cell of `bytes` bytes, and every slot that leads into the allocation leads to that cell only.
bool one_cell_per_thread(std::span<const JointPart> parts, Range allocation, uint32_t cell, uint32_t* bytes, std::vector<JointSpec::PrivateSlot>* slots) {
  const ConcreteAccess* first = nullptr;
  for (uint32_t i = 0; i < parts.size(); i++) {
    for (const ConcreteAccess& a : parts[i].fp->accesses) {
      if (!a.hull.overlaps(allocation)) continue;
      if (a.slot < 0 || (first && !same_geometry(*first, a))) return false;
      if (!first) first = &a;
      const auto same = [&](const JointSpec::PrivateSlot& p) { return p.part == i && p.slot == uint32_t(a.slot); };
      if (std::none_of(slots->begin(), slots->end(), same)) slots->push_back({i, uint32_t(a.slot), cell});
    }
  }
  if (!first || !injective(*first, first->guard)) return false;
  // A slot that also leads somewhere else is not a cell.
  for (const JointSpec::PrivateSlot& p : *slots) {
    for (const ConcreteAccess& a : parts[p.part].fp->accesses) if (uint32_t(a.slot) == p.slot && !same_geometry(*first, a)) return false;
  }
  const int64_t size = first->extra_hi - first->extra_lo;
  *bytes = uint32_t(size);
  return size > 0 && size <= 16;
}

}  // namespace

bool describe_joint(std::span<const JointPart> parts, std::span<const Range> dead, JointSpec* spec) {
  constexpr size_t kMaxParts = 24;
  constexpr uint32_t kMaxParamBytes = 2048;
  if (parts.size() < 2 || parts.size() > kMaxParts) return false;
  const GwLaunch& shape = parts[0].op->launch;
  const KernelInfo& mode = *parts[0].op->plan->info;
  for (const JointPart& p : parts) {
    const GwLaunch& l = p.op->launch;
    if (!p.kernel || !std::equal(l.grid, l.grid + 3, shape.grid) || !std::equal(l.block, l.block + 3, shape.block)) return false;
    if (p.op->plan->info->ftz != mode.ftz || p.op->plan->mxcsr != parts[0].op->plan->mxcsr || p.op->plan->contract != parts[0].op->plan->contract) return false;
    spec->infos.push_back(p.op->plan->info);
  }
  if (spec->param_bytes() > kMaxParamBytes) return false;
  for (const Range& allocation : dead) {
    std::vector<JointSpec::PrivateSlot> slots;
    uint32_t bytes = 0;
    if (!one_cell_per_thread(parts, allocation, uint32_t(spec->cell_bytes.size()), &bytes, &slots)) continue;  // stays in memory, which is always right
    spec->cell_bytes.push_back(bytes);
    spec->private_slots.insert(spec->private_slots.end(), slots.begin(), slots.end());
  }
  return true;
}

std::vector<JointLaunch::Line> JointLaunch::parameters(std::span<const JointPart> parts) const {
  std::vector<Line> block((spec_.param_bytes() + 63) / 64 + 1);
  std::memset(block.data(), 0, block.size() * sizeof(Line));
  char* p = block[0].bytes;
  for (size_t i = 0; i < parts.size(); i++) std::memcpy(p + spec_.param_offset(i), parts[i].op->launch.params, spec_.infos[i]->param_bytes);
  return block;
}

void JointLaunch::build(std::span<const JointPart> parts, JointSpec spec) {
  State expected = State::New;
  if (!state_.compare_exchange_strong(expected, State::Building)) return;
  spec_ = std::move(spec);
  std::vector<jit::Kernel*> kernels;
  for (const JointPart& p : parts) kernels.push_back(p.kernel);
  GwLaunch launch = parts[0].op->launch;
  const uint32_t contract = parts[0].op->plan->contract;
  g_building.fetch_add(1);
  jit::Engine::get().submit_background([self = shared_from_this(), kernels, launch, contract, block = parameters(parts)]() mutable {
    launch.params = block.data();
    const gwResult r = [&] {
      auto kernel = joint_kernel(kernels, self->spec_);
      if (!kernel.ok()) return set_error(kernel.error());
      auto plan = (*kernel)->plan(Dim3(launch.grid[0], launch.grid[1], launch.grid[2]), Dim3(launch.block[0], launch.block[1], launch.block[2]), 0, contract);
      if (!plan.ok()) return set_error(plan.error());
      launch.plan = *plan;
      auto code = (*kernel)->ensure(**plan, launch);
      if (!code.ok()) return set_error(code.error());
      self->plan_ = *plan;
      return GW_OK;
    }();
    if (r == GW_OK) g_built.add();
    else log(2, "fuse: no joint kernel for %zu launches: %s", kernels.size(), std::string(error_detail()).c_str());
    self->state_.store(r == GW_OK ? State::Ready : State::Impossible, std::memory_order_release);
    g_building.fetch_sub(1);
  });
}

rt::Fault JointLaunch::run(std::span<const JointPart> parts, ExecEnv& env) {
  const std::vector<Line> block = parameters(parts);
  rt::LaunchOp op{plan_, parts[0].op->launch};
  op.launch.params = block.data();
  op.launch.plan = plan_;
  std::vector<uint64_t> slots(plan_->info->slots.size());
  load_slots(*plan_->info, op.launch.params, plan_->globals, slots.data());
  analysis::ConcreteFootprint fp;
  footprint_of_plan(op, slots.data(), &fp);
  const uint64_t t0 = now_ns();
  const rt::Fault f = run_launch(op, &fp, env);
  if (f) return f;
  record.record(double(now_ns() - t0));
  g_joint_runs.add();
  return rt::kNoFault;
}

void JointLaunch::wait_for_builds() {
  if (g_building.load() > 0) jit::Engine::get().wait_idle();
}

}  // namespace gw::planner
