// canary.h - a second opinion on a lifted launch: a few of its blocks are run as they were written, on top of the result. Private to lift.
//
// If the plan is right, nothing changes: the launch must write each cell once and read none of them (LiftedPlan::repeatable). Otherwise the memory from before the
// launch is put back, so that it can run as submitted. The proof obligations of the matcher come first; this guards against mistakes in them.
#pragma once
#include "lift/lift_with_slots.h"
#include "planner/pass.h"
#include "runtime/arena.h"

namespace gw::lift {

class Canary {
 public:
  // plain_ns: expected time of the whole launch as written, to judge what the check may cost.
  Canary(const LiftedPlan& plan, const uint64_t* slots, const rt::LaunchOp& op, double plain_ns);
  bool affordable() const { return samples_ > 0; }

  rt::Fault before();                  // copies the bytes that the plan is going to write
  // After the plan has run. *right: whether the sampled blocks reproduce its results.
  rt::Fault check(planner::ExecEnv& env, uint64_t seed, bool* right);
  rt::Fault undo();                    // puts back what before() saw

 private:
  rt::Fault copy(rt::ScratchLease& to);
  rt::Fault run_samples(planner::ExecEnv& env, uint64_t seed, bool* ran);
  rt::Fault compare(bool* same);

  const LiftedPlan& plan_;
  const rt::LaunchOp& op_;
  std::vector<Range> written_;         // disjoint
  size_t bytes_ = 0;
  uint32_t samples_ = 0;               // blocks
  rt::ScratchLease before_, after_;
};

}  // namespace gw::lift
