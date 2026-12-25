// joint_launch.h - a group of launches run as one launch of a joint kernel that is compiled in the background. Private to the planner.
#pragma once
#include <atomic>
#include <memory>
#include <span>
#include <vector>

#include "analysis/footprint.h"
#include "planner/graph.h"
#include "planner/joint.h"
#include "planner/knowledge.h"

namespace gw::planner {

struct JointPart {
  const rt::LaunchOp* op;
  const analysis::ConcreteFootprint* fp;
  jit::Kernel* kernel;
};

// How to join the launches. False if they have different shapes or modes. `dead`: allocations whose contents nobody needs after the group; those that every
// launch uses cell by cell become private. That all dependences stay inside a thread is for the caller to prove.
bool describe_joint(std::span<const JointPart> parts, std::span<const Range> dead, JointSpec* spec);

// One per group signature, kept in its recipe. Holds no device addresses.
class JointLaunch : public std::enable_shared_from_this<JointLaunch> {
 public:
  Measured record;

  bool ready() const { return state_.load(std::memory_order_acquire) == State::Ready; }
  // Starts the compilation unless it was started before. Returns at once.
  void build(std::span<const JointPart> parts, JointSpec spec);
  // Only if ready(), for launches with the signature it was built for.
  rt::Fault run(std::span<const JointPart> parts, ExecEnv& env);

  // Returns when no compilation refers to a kernel any more: call it before kernels are destroyed.
  static void wait_for_builds();

 private:
  enum class State : uint8_t { New, Building, Ready, Impossible };
  // A parameter block as generated code wants it: aligned, with 64 readable bytes behind it.
  struct alignas(64) Line { char bytes[64]; };
  std::vector<Line> parameters(std::span<const JointPart> parts) const;

  std::atomic<State> state_{State::New};
  JointSpec spec_;                   // its infos belong to the kernels
  jit::LaunchPlan* plan_ = nullptr;
};

}  // namespace gw::planner
