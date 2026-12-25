// lift_with_slots.h - lift() for callers that know the slot values: the planner looks ahead, so a __constant__ variable may not have its value yet. Private.
#pragma once
#include <optional>

#include "lift/lift.h"
#include "lift/sort_step.h"

namespace gw::lift {

struct LiftedPlan : LiftPlan {
  bool repeatable = false;             // the launch stores every cell once and never reads a cell that it stores
};

// What is to be known about a launch: how to replace it, or what it contributes to a sequence that can be replaced, or neither.
struct Reading {
  std::optional<LiftedPlan> plan;
  std::optional<SortStep> step;
  std::string why;                     // there is no plan
};
// slots: one value per KernelInfo::slots. Reads neither launch.params nor any other memory of the launch. Never throws.
Reading read_launch(const llvm::Function& canonical, const KernelInfo& info, const GwLaunch& launch, const uint64_t* slots, uint32_t contract);

}  // namespace gw::lift
