// place.cpp - streaming stores for launches whose output is much larger than the caches.
//
// An ordinary store reads the cache line before it overwrites it, so a launch that only writes moves its output over the memory bus twice. Streaming stores
// do not, but they also throw the data out of the caches: worth it only if it would not have stayed there anyway. The code is a variant of its own, compiled in the
// background when a launch looks like a candidate; until it is there, and if it turns out slower, the launch runs as always.
#include <algorithm>
#include <atomic>

#include "base/env.h"
#include "planner/bulk.h"
#include "planner/knowledge.h"
#include "planner/passes.h"
#include "planner/plain.h"
#include "planner/window.h"

namespace gw::planner {
namespace {

using Id = PendingGraph::Id;
using analysis::ConcreteAccess;
using analysis::Mode;

struct Recipe {
  std::atomic<const jit::Variant*> variant{nullptr};  // the streaming one, as long as the kernel lives. Null: not compiled, or impossible
};

class StreamingLaunch final : public Action {
 public:
  StreamingLaunch(const rt::LaunchOp& op, const analysis::ConcreteFootprint* fp, const jit::Variant* v, std::shared_ptr<Measured> record, double plain_ns)
      : op_(op), fp_(fp), variant_(v), record_(std::move(record)), plain_ns_(plain_ns) {
    op_.launch.flags |= GW_LAUNCH_NT_STORES;
  }
  ActionInfo info() const override {
    ActionInfo i;
    i.pass = "place";
    i.backend = jit::backend_name(variant_->spec.backend);
    i.detail = "streaming stores";
    i.used_contract = variant_->traits.used_contract;
    i.threads = op_.launch.nblocks * op_.launch.threads_per_block;
    i.est_ns = record_->expected(plain_ns_ * 0.8);
    return i;
  }
  rt::Fault run(ExecEnv& env) override {
    jit::Choice c;
    c.v[0] = variant_;
    c.n = 1;
    const uint64_t t0 = now_ns();
    const rt::Fault f = run_choice(op_, c, fp_, env, nullptr);
    if (!f) record_->record(double(now_ns() - t0));
    return f;
  }

 private:
  rt::LaunchOp op_;                  // a copy, because of the flag
  const analysis::ConcreteFootprint* fp_;
  const jit::Variant* variant_;
  std::shared_ptr<Measured> record_;
  double plain_ns_;
};

class Place final : public Pass {
 public:
  const char* name() const override { return "place"; }
  int order() const override { return kOrderPlace; }

  bool run(PendingGraph& g) override {
    bool changed = false;
    for (Id i = 0; i < g.size(); i++) {
      const PendingGraph::Node& n = g.node(i);
      if (n.op->kind != rt::OpKind::Launch || n.state != PendingGraph::State::Pending || !n.fp->known || !streams(*n.fp)) continue;
      const Id one[1] = {i};
      const uint64_t key = g.signature(one);
      const std::shared_ptr<const Recipe> recipe = recipe_for(g, n, key);
      const jit::Variant* v = recipe->variant.load(std::memory_order_acquire);
      if (!v) continue;
      const double plain = plain_cost(*n.op);
      const auto record = measured("place.action", key, plain);
      if (record->loses()) continue;
      changed |= g.replace(one, std::make_unique<StreamingLaunch>(n.op->launch, n.fp, v, record, plain)) == GW_OK;
    }
    return changed;
  }

 private:
  // Dense output of more than the caches hold, not read by the launch itself.
  static bool streams(const analysis::ConcreteFootprint& fp) {
    size_t bytes = 0;
    for (const Range& w : fp.writes) {
      const bool read = std::any_of(fp.reads.begin(), fp.reads.end(), [&](const Range& r) { return r.overlaps(w); });
      if (!read) bytes += w.size();
    }
    if (bytes <= streaming_threshold()) return false;
    return std::any_of(fp.accesses.begin(), fp.accesses.end(), [](const ConcreteAccess& a) { return a.mode == Mode::Write && a.exact; });
  }

  static std::shared_ptr<const Recipe> recipe_for(PendingGraph& g, const PendingGraph::Node& n, uint64_t key) {
    if (auto known = std::static_pointer_cast<const Recipe>(g.recipe("place", key))) return known;
    auto recipe = std::make_shared<Recipe>();
    const jit::Variant* best = n.op->launch.plan->cls->best.load();
    if (!best) return recipe;        // nothing has been compiled yet: ask again next time
    g.store_recipe("place", key, recipe);
    jit::CompileSpec spec = best->spec;
    if (spec.backend == jit::BackendId::Interp) return recipe;
    spec.nt = true;
    n.kernel->request(spec, [recipe](const jit::Variant* v) { recipe->variant.store(v, std::memory_order_release); });
    return recipe;
  }
};

}  // namespace

std::unique_ptr<Pass> make_place_pass() { return std::make_unique<Place>(); }

}  // namespace gw::planner
