// pass.h - the pass interface. FROZEN CONTRACT. Module: planner; implemented by planner, lift, timetile and every later invention.
//
// Adding a pass: implement Pass in its own directory src/passes/<name>/ (library gw_pass_<name>, links gw_plancore), export a factory
// `std::unique_ptr<Pass> make_<name>_pass()`, add one line to src/planner/builtin_passes.cpp and one add_subdirectory. The pass is then switchable
// (GW_PASSES), listed by gwPassName, counted, traced, and covered by the oracle.
#pragma once
#include <cstdint>
#include <memory>

#include "planner/graph.h"

namespace gw::planner {

// Passes run in increasing order. Leave gaps. A later pass can outbid an earlier one (PendingGraph::replace).
enum PassOrder : int {
  kOrderElide = 100,      // dead or repeated launches (repeated: off by default, it turns throughput measurements into fiction)
  kOrderReuse = 300,      // incremental recomputation from versions and memo facts
  kOrderLift = 400,       // recognise algorithms, call library kernels
  kOrderTimeTile = 500,   // repeated stencils in time
  kOrderLoops = 550,      // LaunchLoops that lift and time-tile left alone: fused, column-wise, nested or parallel over launches
  kOrderFuse = 600,       // group conflicting-but-aligned launches: tile by tile, then joint code; dead temporaries live in scratch
  kOrderPrune = 650,      // run less of a launch: interval twins, certified cheap routes, value guards
  kOrderPlace = 700,      // streaming stores, prefetch, placement for what is left
};

class Pass {
 public:
  virtual ~Pass() = default;
  virtual const char* name() const = 0;     // [a-z0-9-]+, static, unique: the word used in GW_PASSES
  virtual int order() const = 0;
  virtual bool default_on() const { return true; }
  // Relaxations the pass can exploit (GW_CONTRACT_*); it still must consult PendingGraph::contract per node set. 0: always exact.
  virtual uint32_t contracts() const { return 0; }
  // Smallest window worth calling run() for, in Launch nodes (a LaunchLoop counts as its launches).
  virtual uint32_t min_launches() const { return 1; }
  // Observe and rewrite. Returns true if anything changed. Runs with the executor lock held, on the thread that wants the results: budget is 5% of
  // the time it expects to save, and never more than 1 ms on a signature seen for the first time (compile in the background and store a recipe).
  // Must not touch device memory except through versions, facts and bounded sampling of ranges that no pending operation writes.
  virtual bool run(PendingGraph& g) = 0;
  // Tell the pass how its action did: actual versus info().est_ns. A pass should stop proposing what loses.
  virtual void feedback(const ActionInfo& info, uint64_t actual_ns) { (void)info; (void)actual_ns; }
  // Forget everything that refers to this kernel or allocation.
  virtual void forget_kernel(const jit::Kernel*) {}
};

}  // namespace gw::planner
