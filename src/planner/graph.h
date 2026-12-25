// graph.h - the pending launch graph that planner passes observe and rewrite. FROZEN CONTRACT. Module: planner.
//
// "A launch is a claim to be proved, not work to be done." The planner takes a window of the log, turns it into a PendingGraph (nodes in submission
// order, footprints evaluated with the real arguments, dependences computed from addresses), and offers it to every enabled pass in order. A pass
// replaces a set of nodes by an Action that has the same effect on memory, or leaves them alone. What nobody replaces runs as submitted.
//
// Legality is the pass's responsibility, and it is always shown with facts the graph provides: footprints, versions, liveness, value guards. A pass
// that cannot prove something does nothing. The differential oracle runs every sequence with every pass on, off and alone.
//
// Looking ahead. Footprints are computed before the launches run, from the values that Const slots WILL have. If an earlier operation of the window writes a
// variable that a launch has Const slots in, the graph takes the value from it when that is a Copy whose source is staged (Op::staged: the usual
// cudaMemcpyToSymbol per step); in every other case the window ends before that launch. A LaunchLoop that may itself write such a variable is a fence and is run
// launch by launch. Node::slots holds the values used. Guards of variants are different: Tuner::choose reads current memory, so call it from Action::run,
// never while planning.
//
// Running a launch on other memory than its arguments say (a dead temporary kept in scratch) is legal only if KernelSummary::rebasable says so for the slot, all
// threads that touch the bytes are run by the action, and the bytes are dead afterwards.
#pragma once
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "analysis/footprint.h"
#include "jit/engine.h"
#include "runtime/device.h"
#include "runtime/ledger.h"

namespace gw::planner {

// What an action may use while it runs. All pointers are valid for the duration of run().
struct ExecEnv {
  uint32_t slot;                     // slot of the leading thread; parallel_for may be used
  rt::Ledger& ledger;
  jit::Engine& engine;
  jit::Tuner& tuner;
};

struct ActionInfo {
  const char* pass = "";             // static string: Pass::name()
  const char* backend = "";          // static string for gwLaunchReport::backend
  std::string detail;                // one line for GW_LOG=2
  uint32_t used_contract = 0;        // relaxations that influence the result
  uint64_t threads = 0, threads_skipped = 0;  // logical threads covered, and those whose arithmetic was not performed
  double est_ns = 0;                 // expected wall time; the graph rejects a replacement that is not expected to be faster
};

// The replacement of one or more nodes.
class Action {
 public:
  virtual ~Action() = default;
  virtual ActionInfo info() const = 0;
  // Do the work, using all slots. Returns rt::kNoFault or the fault. On a fault memory may be partially written, as after a failed launch.
  // Must call ledger.note_write for what it writes unless that is covered by the replaced nodes' write footprints (then the executor does it).
  virtual rt::Fault run(ExecEnv& env) = 0;
};

class PendingGraph {
 public:
  using Id = uint32_t;
  enum class State : uint8_t { Pending, Replaced, Dead };
  struct Node {
    const rt::Op* op;                          // Launch, LaunchLoop, Native, Copy, Copy2D, Set, Free, HostFn, EventRecord
    const analysis::ConcreteFootprint* fp;     // Launch: concretised; LaunchLoop: hull over all iterations; others: exact spans. Never null
    jit::Kernel* kernel;                       // Launch only
    const uint64_t* slots;                     // Launch only: one value per KernelInfo::slots
    State state;
    bool fence;                                // HostFn, timing EventRecord, a LaunchLoop that changes its own Const slots: nothing may move
                                               // across, and passes may not merge across
  };

  // --- observe
  uint32_t size() const;
  const Node& node(Id i) const;                // i in submission order
  // Direct predecessors: j < i whose footprint conflicts with i's, transitively reduced. Fences depend on everything before them.
  std::span<const Id> preds(Id i) const;
  bool reaches(Id from, Id to) const;          // a dependence path exists
  // Intersection of the operations' contracts: the relaxations a combined replacement may use.
  uint32_t contract(std::span<const Id> nodes) const;
  // Is any byte of r possibly read after node i has run? False only if the window proves it: every later access is a covering write or a Free of
  // the allocation. Memory that stays allocated at the end of the window is live.
  bool live_after(gw::Range r, Id i) const;
  // How often this exact pattern (kernels, shapes, scalars, aliasing) was executed before, and how long it took; {0,0} if never.
  struct History { uint64_t runs; double mean_ns; };
  History history(std::span<const Id> nodes) const;
  // Pointer-independent identity of a node set: kernel content hashes, shapes, contracts, the values of all slots that are not pointers, and pointer slots
  // as (allocation ordinal, offset). Parameter bytes that belong to no slot do not count: the kernels never look at them. Equal signatures: a recipe
  // found for one applies to the other after rebinding pointers.
  uint64_t signature(std::span<const Id> nodes) const;
  std::vector<uintptr_t> pointer_binding(std::span<const Id> nodes) const;  // allocation bases, by ordinal

  // --- recipes: the plan cache. A pass stores what it learned about a signature, including "nothing to gain" (store a null-like recipe).
  // Shared between all windows, bounded, thread-safe. Values must not contain pointers into device memory.
  std::shared_ptr<const void> recipe(const char* pass, uint64_t signature) const;
  void store_recipe(const char* pass, uint64_t signature, std::shared_ptr<const void> r);

  // --- rewrite
  // Replace `nodes` (sorted) by `a`. Checks that the set is convex (no path leaves and re-enters it, also through sets already replaced), contains no fence,
  // and that a->info().used_contract is within contract(nodes). GW_ERROR_INVALID_VALUE with a detail otherwise; nothing changes then. Free nodes may be
  // included: the executor then frees after the action. The action runs once all predecessors of the set have run.
  //
  // This is a bid. The set may contain nodes that another action already covers, if it covers that action completely: when a->info().est_ns is less than what
  // it displaces (the sum of the displaced actions, plus the plain cost of the pending nodes), the old actions are dropped, else GW_ERROR_NOT_PERMITTED and nothing
  // changes. So the order of passes decides who proposes first, not who wins. Bids are final after the last pass; only then feedback() is called.
  gwResult replace(std::span<const Id> nodes, std::unique_ptr<Action> a);
  // The action that covers node i at the moment and the nodes it covers; null and empty for a Pending node.
  const ActionInfo* covered_by(Id i) const;
  std::span<const Id> group(Id i) const;
  // Turn a Pending LaunchLoop into its individual launches, at most max_launches of them; if it has more, the rest stays one LaunchLoop node behind them. Renumbers:
  // every Id obtained before is invalid. For passes that work on launches (lift, time tiling); undone if nobody replaces the launches.
  gwResult expand(Id loop, uint64_t max_launches);
  // Remove launches (Pending) whose results nobody can observe. Same checks; every written byte must be dead or overwritten.
  gwResult kill(std::span<const Id> nodes, const char* pass);

  struct Impl;
  explicit PendingGraph(std::unique_ptr<Impl>);
  ~PendingGraph();

 private:
  std::unique_ptr<Impl> p_;
};

}  // namespace gw::planner
