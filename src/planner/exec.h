// exec.h - runs a planned graph: order, ledger, reports, retirement. Private to the planner.
#pragma once
#include <functional>
#include <string_view>

#include "planner/plain.h"
#include "planner/window.h"

namespace gw::planner {

// One operation exactly as submitted, whatever its kind, except HostFn, which belongs to the log. fp may be null. Does not talk to the ledger.
rt::Fault run_op(const rt::Op& op, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info);

// Tells the ledger that an operation with this footprint is about to run.
void announce(rt::Ledger& ledger, const analysis::ConcreteFootprint& fp);

struct GraphRunner {
  PendingGraph::Impl& g;
  ExecEnv& env;
  std::function<uint32_t(std::string_view pass)> pass_bit;                     // for gwLaunchReport::passes
  std::function<void(const ActionInfo& info, uint64_t actual_ns)> feedback;
  std::function<void(uint32_t node)> done;                                      // called when a node, dead ones included, needs nothing any more
  std::function<rt::Fault(const rt::Op& loop)> rest;                            // runs what expand() left over of a loop

  // Runs everything in an order that respects the dependences and otherwise the order of submission. Stops at the first fault.
  rt::Fault run();

 private:
  rt::Fault run_single(PendingGraph::Id i);
  rt::Fault run_plain(PendingGraph::Id i);
  rt::Fault run_group(uint32_t group);
  void report(PendingGraph::Id i, const RunInfo& info, uint32_t passes, uint64_t threads_skipped);
};

// GW_CHECK: runs the nodes of a group one by one on the plain path, keeps the result, puts memory back, runs the action, and compares. Aborts with a
// diagnosis if the two differ by more than the used contract allows. Falls back to just running the action if the nodes cannot be run twice.
rt::Fault run_checked(PendingGraph::Impl& g, const PendingGraph::Impl::Group& group, ExecEnv& env);
// One in GW_CHECK groups.
bool check_is_due();

}  // namespace gw::planner
