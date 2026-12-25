// knowledge.h - what the planner remembers between windows. Private to the planner. Bounded and thread-safe.
//
// Three tables: recipes (what a pass learned about a signature), histories (how often and how fast an exact pattern ran), and the wall time of
// launches on the plain path. All of it can be thrown away at any time; nothing but speed depends on it.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>

#include "jit/plan.h"
#include "planner/graph.h"

namespace gw::planner {

class Knowledge {
 public:
  static Knowledge& get();

  std::shared_ptr<const void> recipe(std::string_view pass, uint64_t signature) const;
  void store_recipe(std::string_view pass, uint64_t signature, std::shared_ptr<const void> r);

  PendingGraph::History history(uint64_t signature) const;
  void record_run(uint64_t signature, uint64_t ns);

  // Expected wall time of a launch on the plain path: learned from earlier launches of the plan, else from the tuner's estimate, else 0 (no idea).
  double plain_ns(const jit::LaunchPlan& plan, const GwLaunch& launch) const;
  void record_plain(const jit::LaunchPlan& plan, uint64_t ns);
  PendingGraph::History plain_history(const jit::LaunchPlan& plan) const;
  // Launches on the plain path since the tuner settled on a variant. What a launch cost before that says nothing about the next one.
  uint64_t settled_runs(const jit::LaunchPlan& plan) const;

  // A kernel dies. Signatures cannot be traced back to kernels, and recipes may hold code derived from it: everything goes.
  void forget_all();

 private:
  static constexpr size_t kMaxEntries = 8192;  // per table; a full table is emptied, which costs one round of planning
  struct Mean { uint64_t runs = 0; double ns = 0; void add(uint64_t sample); };
  struct PlainMean : Mean { bool settled = false; };  // of launches since the tuner made its choice, or before it
  mutable std::mutex mu_;
  std::unordered_map<uint64_t, std::shared_ptr<const void>> recipes_;
  std::unordered_map<uint64_t, Mean> histories_;
  std::unordered_map<const jit::LaunchPlan*, PlainMean> plain_;
};

// The usual recipe of a pass: how fast its action turned out to be, against the launches one by one. Kept under the signature of the nodes.
struct Measured {
  std::atomic<uint64_t> runs{0};
  std::atomic<double> best_ns{0};
  std::atomic<double> plain_ns{0};             // 0 as long as nobody knows

  void record(double ns);
  bool loses() const;                          // tried often enough, and it is not worth it
  // Expected time of the next run; `guess` until there is a measurement.
  double expected(double guess) const { return runs.load() ? best_ns.load() : guess; }
};
// The record of this pass for this signature, made on first use.
std::shared_ptr<Measured> measured(std::string_view pass, uint64_t signature, double plain_ns);

// Bandwidth used for operations that nobody has timed: copies and fills.
double bulk_ns(size_t bytes);

}  // namespace gw::planner
