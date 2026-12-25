// window.h - the storage behind PendingGraph and what the executor may do with it. Private to the planner.
#pragma once
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "planner/graph.h"
#include "planner/ranges.h"

namespace gw::planner {

// Computes the footprint of a launch whose slots have the given values. Tests replace it; the engine uses FootprintPlan.
using FootprintFn = std::function<void(const rt::LaunchOp&, const uint64_t* slots, analysis::ConcreteFootprint*)>;
void footprint_of_plan(const rt::LaunchOp& op, const uint64_t* slots, analysis::ConcreteFootprint* out);
// Replaces it for all graphs, for tests whose kernels are C++ functions. An empty function restores the default. Only while the planner is idle.
void set_footprints_for_tests(FootprintFn fn);

// The launch record of a plan with a fixed grid.
GwLaunch launch_of(const jit::LaunchPlan& plan, const void* params);

// One launch of a LaunchLoop, with its parameter block. Address-stable while it is in use.
struct LoopLaunch {
  alignas(64) char params[GW_FAST_WORDS * 8 + 64];  // generated code may read 64 bytes past the end
  rt::LaunchOp op;

  // Iteration `iter`, position k.
  void set(const rt::LaunchLoop& loop, uint64_t iter, uint32_t k);
};

// How the slots of launch k of a loop body move from one iteration to the next.
struct BodyMotion {
  std::vector<uint64_t> slots;       // in iteration 0
  std::vector<int64_t> step;         // per slot and iteration
  // All slots move in straight lines, and those that move reach the footprint only as plain bases of accesses, each inside one allocation. So the
  // footprint of iteration i is that of iteration 0, shifted access by access.
  bool only_bases_move = false;
};
BodyMotion motion_of(const rt::LaunchLoop& loop, uint32_t k);

struct PendingGraph::Impl {
  static constexpr uint32_t kNone = ~0u;

  struct Item {                      // one per node, same index
    analysis::ConcreteFootprint fp;
    std::vector<uint64_t> slots;
    double plain_ns = 0;             // expected on the plain path; 0 = no idea
    uint64_t seq = 0;                // position of the operation in the log
    uint32_t group = kNone;
    uint32_t expansion = kNone;      // this launch came out of expand(): index into expansions
    const char* killed_by = "";      // Dead: the pass that dropped it
    bool repeatable = false;         // running the operation again on the same memory gives the same bytes (for loops: as far as footprints were evaluated)
  };
  struct Group {
    std::vector<Id> nodes;           // empty: displaced
    std::unique_ptr<Action> action;
    ActionInfo info;
    double plain_ns = 0;             // what the nodes would cost on the plain path
  };
  struct Expansion {                 // storage of the launches made from one loop
    const rt::Op* loop;              // the operation that was expanded
    uint32_t parent = kNone;         // set if that was itself the rest of an earlier expansion
    std::deque<LoopLaunch> launches;
    std::deque<rt::Op> ops;
    std::deque<rt::LaunchLoop> rest;
  };

  std::vector<Node> nodes;
  std::vector<std::unique_ptr<Item>> items;
  std::vector<std::unique_ptr<Item>> spare;  // recycled: their vectors keep their capacity
  std::vector<std::unique_ptr<Group>> groups;
  std::deque<Expansion> expansions;

  // Dependences. preds is transitively reduced; row i of reach has bit j if there is a path from j to i.
  std::vector<uint32_t> pred_begin, succ_begin;
  std::vector<Id> pred_list, succ_list;
  std::vector<uint64_t> reach;
  uint32_t reach_words = 0;

  // --- building
  void clear();
  // Appends an operation. False: the window has to end before it, because it depends on a constant whose value is not known yet.
  bool add(const rt::Op& op, uint64_t seq);
  void link();                       // computes the dependences; after the last add()

  bool path(Id from, Id to) const { return reach[size_t(to) * reach_words + from / 64] >> (from % 64) & 1; }
  bool alive(Id i) const { return nodes[i].state != State::Dead; }
  // The parts of r that somebody may still read after node i. Reads and writes of group `skip` do not count.
  RangeSet live_parts(Range r, Id i, uint32_t skip = kNone) const;
  // Would the graph of groups stay acyclic if `set` (sorted) became one more group, swallowing the groups it covers?
  bool stays_acyclic(std::span<const Id> set) const;
  gwResult replace(std::span<const Id> set, std::unique_ptr<Action> a);
  gwResult kill(std::span<const Id> set, const char* pass);
  gwResult expand(Id loop, uint64_t max_launches);
  // Puts loops back together of whose launches nobody replaced any.
  void undo_unused_expansions();
  uint64_t signature(std::span<const Id> set, std::vector<uintptr_t>* bases) const;

 private:
  std::unique_ptr<Item> new_item(uint64_t seq);
  bool load_slots_ahead(const rt::Op& op, const jit::LaunchPlan& plan, const void* params, std::vector<uint64_t>* slots) const;
  void describe_loop(const rt::LaunchLoop& loop, Item* item, bool* fence);
};

// Marks memory that the host may look at whenever it likes: its contents matter at any time.
bool host_may_watch(Range r);
// Expected wall time of an operation as submitted, loops launch by launch. 0: no idea.
double plain_cost(const rt::Op& op);
// Launches whose kernels print, assert or allocate: never skipped, never run twice.
bool has_host_effects(const rt::Op& op);

}  // namespace gw::planner
