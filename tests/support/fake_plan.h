// fake_plan.h - a jit::LaunchPlan without the JIT, for tests of runtime and planner parts. FROZEN CONTRACT. Header-only, no LLVM.
#pragma once
#include "jit/plan.h"

namespace gwt {

// Code is a C++ function with the signature of a Blocks entry. The footprint is unknown (`plan.footprint` stays null) unless the test sets one.
struct FakePlan {
  FakePlan(gw::KernelInfo info_, gw::Dim3 grid, gw::Dim3 block, gw::GwBlocksFn code) : info(std::move(info_)) {
    variant.blocks = code;
    variant.spec.backend = gw::jit::BackendId::Scalar;
    cls.best = &variant;
    plan.fast.grid_xy = uint64_t(grid.y) << 32 | grid.x;
    plan.fast.block_xy = uint64_t(block.y) << 32 | block.x;
    plan.fast.grid_z = grid.z;
    plan.fast.block_z = block.z;
    plan.cls = &cls;
    plan.info = &info;
    plan.summary = &summary;
    plan.grid = grid;
    plan.block = block;
    plan.shared_bytes = info.static_shared;
    plan.mxcsr = info.mxcsr(0);
  }
  FakePlan(const FakePlan&) = delete;
  FakePlan& operator=(const FakePlan&) = delete;

  gw::KernelInfo info;
  gw::analysis::KernelSummary summary;
  gw::jit::Variant variant;
  gw::jit::PlanClass cls;
  gw::jit::LaunchPlan plan;
};

}  // namespace gwt
