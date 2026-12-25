#include "planner/knowledge.h"

#include <algorithm>

#include "runtime/pool.h"

namespace gw::planner {
namespace {
uint64_t recipe_key(std::string_view pass, uint64_t signature) { return hash_bytes(pass.data(), pass.size(), signature); }
}  // namespace

Knowledge& Knowledge::get() {
  static Knowledge* k = new Knowledge;
  return *k;
}

void Knowledge::Mean::add(uint64_t sample) {
  runs++;
  const double weight = std::max(1.0 / double(runs), 0.2);  // plain mean first, then an exponential one: data and machine change
  ns += (double(sample) - ns) * weight;
}

std::shared_ptr<const void> Knowledge::recipe(std::string_view pass, uint64_t signature) const {
  std::lock_guard g(mu_);
  auto it = recipes_.find(recipe_key(pass, signature));
  return it == recipes_.end() ? nullptr : it->second;
}

void Knowledge::store_recipe(std::string_view pass, uint64_t signature, std::shared_ptr<const void> r) {
  std::unordered_map<uint64_t, std::shared_ptr<const void>> dropped;  // destroyed after the lock is released
  std::lock_guard g(mu_);
  if (recipes_.size() >= kMaxEntries) dropped.swap(recipes_);
  recipes_[recipe_key(pass, signature)] = std::move(r);
}

PendingGraph::History Knowledge::history(uint64_t signature) const {
  std::lock_guard g(mu_);
  auto it = histories_.find(signature);
  return it == histories_.end() ? PendingGraph::History{0, 0} : PendingGraph::History{it->second.runs, it->second.ns};
}

void Knowledge::record_run(uint64_t signature, uint64_t ns) {
  std::lock_guard g(mu_);
  if (histories_.size() >= kMaxEntries) histories_.clear();
  histories_[signature].add(ns);
}

double Knowledge::plain_ns(const jit::LaunchPlan& plan, const GwLaunch& launch) const {
  if (!plan.any_grid()) {
    std::lock_guard g(mu_);
    if (auto it = plain_.find(&plan); it != plain_.end()) return it->second.ns;
  }
  const jit::Estimate e = jit::estimate(plan, launch);
  if (e.ns <= 0) return 0;
  constexpr double kForkJoinNs = 500;
  return e.trusted && e.ns < rt::parallel_threshold_ns() ? e.ns : e.ns / rt::num_slots() + kForkJoinNs;
}

void Knowledge::record_plain(const jit::LaunchPlan& plan, uint64_t ns) {
  if (plan.any_grid()) return;
  std::lock_guard g(mu_);
  if (plain_.size() >= kMaxEntries) plain_.clear();
  PlainMean& mean = plain_[&plan];
  if (const bool settled = plan.cls->tuning.load(std::memory_order_acquire) == 2; settled != mean.settled) {
    mean = {};
    mean.settled = settled;
  }
  mean.add(ns);
}

uint64_t Knowledge::settled_runs(const jit::LaunchPlan& plan) const {
  std::lock_guard g(mu_);
  auto it = plain_.find(&plan);
  return it == plain_.end() || !it->second.settled ? 0 : it->second.runs;
}

PendingGraph::History Knowledge::plain_history(const jit::LaunchPlan& plan) const {
  std::lock_guard g(mu_);
  auto it = plain_.find(&plan);
  return it == plain_.end() ? PendingGraph::History{0, 0} : PendingGraph::History{it->second.runs, it->second.ns};
}

void Knowledge::forget_all() {
  std::unordered_map<uint64_t, std::shared_ptr<const void>> dropped;
  std::lock_guard g(mu_);
  dropped.swap(recipes_);
  histories_.clear();
  plain_.clear();
}

void Measured::record(double ns) {
  double best = best_ns.load();
  while ((best == 0 || ns < best) && !best_ns.compare_exchange_weak(best, ns)) {}
  runs.fetch_add(1);
}

bool Measured::loses() const {
  constexpr uint64_t kEnoughRuns = 4;
  constexpr double kTolerance = 1.05;
  return runs.load() >= kEnoughRuns && plain_ns.load() > 0 && best_ns.load() > plain_ns.load() * kTolerance;
}

std::shared_ptr<Measured> measured(std::string_view pass, uint64_t signature, double plain_ns) {
  Knowledge& all = Knowledge::get();
  auto m = std::const_pointer_cast<Measured>(std::static_pointer_cast<const Measured>(all.recipe(pass, signature)));
  if (!m) {
    m = std::make_shared<Measured>();
    all.store_recipe(pass, signature, m);
  }
  if (plain_ns > 0) m->plain_ns.store(plain_ns);
  return m;
}

double bulk_ns(size_t bytes) {
  constexpr double kBytesPerNs = 10;
  return 200 + double(bytes) / kBytesPerNs;
}

}  // namespace gw::planner
