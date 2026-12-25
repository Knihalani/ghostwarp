// timetile.cpp - the pass: finds runs of launches that repeat over the same iteration space, and runs them tile by tile through time.
//
// Tier 1: unmodified Box entries on trapezoids (trapezoids.h). Always exact: every thread of every launch runs once, after everything it depends on.
#include "timetile/timetile.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "planner/distance.h"
#include "planner/knowledge.h"
#include "planner/plain.h"
#include "planner/tiles.h"
#include "planner/window.h"
#include "runtime/pool.h"
#include "runtime/trace.h"
#include "timetile/slopes.h"
#include "timetile/trapezoids.h"

namespace gw::timetile {
namespace {

using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using planner::Measured;
using planner::PendingGraph;
using Id = PendingGraph::Id;

constexpr uint32_t kMaxLaunches = 128;       // planned together
constexpr uint32_t kMinLaunches = 4;

rt::Counter g_tiled("timetile.launches");

// What is known about a sequence of launches with a given signature. Holds no addresses.
struct Recipe {
  Slopes slopes;
  Schedule schedule;
};

class TimeTileAction final : public planner::Action {
 public:
  struct Launch {
    const rt::LaunchOp* op;
    const ConcreteFootprint* fp;
  };
  std::vector<Launch> launches;
  std::shared_ptr<const Recipe> recipe;
  std::shared_ptr<Measured> record;
  double est_ns = 0;
  uint64_t threads = 0;

  planner::ActionInfo info() const override {
    const Schedule& s = recipe->schedule;
    planner::ActionInfo i;
    i.pass = "time-tile";
    i.backend = "time-tile";
    i.detail = std::to_string(launches.size()) + " launches, " + std::to_string(s.tiles) + " tiles along " + "xyz"[s.split] +
               (s.sweep < 0 ? "" : std::string(", chunks of ") + std::to_string(s.chunk) + " along " + "xyz"[s.sweep]);
    i.threads = threads;
    i.est_ns = est_ns;
    for (const Launch& l : launches) i.used_contract |= l.op->plan->contract;
    return i;
  }

  rt::Fault run(planner::ExecEnv& env) override {
    const Schedule& s = recipe->schedule;
    static Region r;                         // one leader at a time
    r.action = this;
    r.variants.resize(launches.size());
    uint64_t threads_per_call = 1;
    for (int a = 0; a < 3; a++) threads_per_call *= s.full[a];
    size_t frame = 0;
    for (size_t k = 0; k < launches.size(); k++) {
      const rt::LaunchOp& op = *launches[k].op;
      const auto choice = env.tuner.choose(*op.plan, op.launch, launches[k].fp, jit::kBlocks | jit::kBox);
      if (!choice.ok() || !choice->v[0]->box) return run_one_by_one(env);
      r.variants[k] = choice->v[0];
      frame = std::max(frame, r.variants[k]->traits.frame_bytes(op.launch.threads_per_block, threads_per_call));
    }
    if (rt::reserve_worker_memory(0, frame, 0) != GW_OK) return run_one_by_one(env);
    rt::RegionOptions opt;
    opt.mxcsr = launches[0].op->plan->mxcsr;
    const uint64_t t0 = now_ns();
    r.inverted = false;
    if (const rt::Fault f = rt::parallel_for(s.tiles, 1, run_tiles, &r, opt)) return f;
    r.inverted = true;
    if (s.tiles > 1) if (const rt::Fault f = rt::parallel_for(s.tiles - 1, 1, run_tiles, &r, opt)) return f;
    record->record(double(now_ns() - t0));
    g_tiled.add(launches.size());
    return rt::kNoFault;
  }

 private:
  struct Region {
    const TimeTileAction* action;
    std::vector<const jit::Variant*> variants;
    bool inverted;
  };

  static void run_tiles(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    const TimeTileAction& a = *r.action;
    WorkerCtx* w = &rt::worker_ctx(slot);
    for (uint32_t t = begin; t < end; t++) {
      for_parts(a.recipe->schedule, a.recipe->slopes, t, r.inverted, [&](uint32_t k, const Box3& part) {
        const GwLaunch& launch = a.launches[k].op->launch;
        GwBox box;
        if (planner::clip(part, launch, &box)) planner::run_box(*r.variants[k], launch, w, box);
      });
    }
  }

  rt::Fault run_one_by_one(planner::ExecEnv& env) const {
    for (const Launch& l : launches) if (const rt::Fault f = planner::run_launch(*l.op, l.fp, env)) return f;
    return rt::kNoFault;
  }
};

class TimeTile final : public planner::Pass {
 public:
  const char* name() const override { return "time-tile"; }
  int order() const override { return planner::kOrderTimeTile; }
  uint32_t contracts() const override { return GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC; }
  uint32_t min_launches() const override { return kMinLaunches; }

  bool run(PendingGraph& g) override {
    bool changed = false;
    for (Id i = 0; i < g.size(); i++) {
      if (g.node(i).op->kind == rt::OpKind::LaunchLoop && worth_expanding(g, i)) {
        if (g.expand(i, kMaxLaunches) != GW_OK) continue;
      }
      if (!suitable(g.node(i))) continue;
      const std::vector<Id> run = find_run(g, i);
      if (run.size() < kMinLaunches) continue;
      const size_t done = propose(g, run);
      changed |= done > 0;
      if (done) i = run[done - 1];
    }
    return changed;
  }

 private:
  static bool suitable(const PendingGraph::Node& n) {
    if (n.op->kind != rt::OpKind::Launch || n.state != PendingGraph::State::Pending || n.fence) return false;
    const KernelInfo& info = *n.op->launch.plan->info;
    return n.fp->known && n.fp->order_free && info.gid_only && info.free_iteration_space() && !info.host_visible_effects && !n.fp->writes.empty();
  }

  // A loop whose launches could run through time together: each iteration depends on the one before, the same kernels write the same few arrays again.
  static bool worth_expanding(const PendingGraph& g, Id i) {
    const PendingGraph::Node& n = g.node(i);
    if (n.state != PendingGraph::State::Pending || n.fence || !n.fp->known) return false;
    const rt::LaunchLoop& loop = *n.op->loop;
    if (loop.period * loop.iters * loop.reps < kMinLaunches || loop.period > kMaxLaunches / 2) return false;
    size_t bytes = 0;                        // of all arrays that are written
    for (const Range& w : n.fp->writes) bytes += w.size();
    uint64_t threads = 0;
    for (uint32_t k = 0; k < loop.period; k++) {
      const jit::LaunchPlan& plan = *loop.body[k].plan;
      const KernelInfo& info = *plan.info;
      if (!info.gid_only || !info.free_iteration_space() || info.host_visible_effects) return false;
      threads = std::max(threads, plan.grid.count() * plan.block.count());
    }
    // Arrays that are much larger than what one launch can write are not written again and again.
    return bytes <= threads * 64 * (loop.period + 1);
  }

  // Consecutive suitable launches over the same iteration space.
  static std::vector<Id> find_run(const PendingGraph& g, Id first) {
    std::vector<Id> run{first};
    const rt::LaunchOp& a = g.node(first).op->launch;
    for (Id i = first + 1; i < g.size() && run.size() < kMaxLaunches; i++) {
      if (!suitable(g.node(i))) break;
      const rt::LaunchOp& b = g.node(i).op->launch;
      if (b.plan->mxcsr != a.plan->mxcsr) break;
      bool same = true;
      for (int k = 0; k < 3; k++) same &= a.launch.grid[k] * a.launch.block[k] == b.launch.grid[k] * b.launch.block[k];
      if (!same) break;
      run.push_back(i);
    }
    return run;
  }

  static Recipe make_recipe(const PendingGraph& g, std::span<const Id> run) {
    // Launches with the same accesses share one footprint object, so that pairs of them are related only once.
    constexpr size_t kMaxDistinct = 32;      // pairs of them are what planning costs; the run ends before the next one
    std::vector<const ConcreteFootprint*> fps, distinct;
    for (Id i : run) {
      const ConcreteFootprint* fp = g.node(i).fp;
      const auto same = std::find_if(distinct.begin(), distinct.end(), [&](const ConcreteFootprint* o) { return equal(*o, *fp); });
      if (same == distinct.end() && distinct.size() == kMaxDistinct) break;
      fps.push_back(same == distinct.end() ? fp : *same);
      if (fps.back() == fp) distinct.push_back(fp);
    }
    Recipe r;
    r.slopes = slopes_of(fps);
    const GwLaunch& launch = g.node(run[0]).op->launch.launch;
    const uint32_t full[3] = {launch.grid[0] * launch.block[0], launch.grid[1] * launch.block[1], launch.grid[2] * launch.block[2]};
    r.schedule = make_schedule(r.slopes, full, bytes_per_thread(distinct), cpu().l2 * 5 / 8, rt::num_slots());
    return r;
  }

  static bool equal(const ConcreteFootprint& a, const ConcreteFootprint& b) {
    const auto same = [](const ConcreteAccess& x, const ConcreteAccess& y) { return x.mode == y.mode && x.guard == y.guard && planner::same_geometry(x, y); };
    return a.accesses.size() == b.accesses.size() && std::equal(a.accesses.begin(), a.accesses.end(), b.accesses.begin(), same);
  }

  // Bytes that all launches together touch per thread of the iteration space.
  static double bytes_per_thread(const std::vector<const ConcreteFootprint*>& fps) {
    double sum = 0;
    std::vector<const ConcreteAccess*> seen;
    for (const ConcreteFootprint* fp : fps) {
      for (const ConcreteAccess& a : fp->accesses) {
        const bool known = std::any_of(seen.begin(), seen.end(), [&](const ConcreteAccess* o) { return o->hull.overlaps(a.hull); });
        if (known) continue;
        seen.push_back(&a);
        int64_t stride = 0;                  // along the innermost axis on which the access moves
        for (int k = 2; k >= 0; k--) if (a.gid_affine && a.tid_stride[k]) stride = std::abs(a.tid_stride[k]);
        sum += double(std::min<int64_t>(stride, 64));
      }
    }
    return std::max(sum, 1.0);
  }

  // Replaces the first launches of the run. Returns how many.
  size_t propose(PendingGraph& g, std::span<const Id> run) {
    const uint64_t key = g.signature(run);
    auto recipe = std::static_pointer_cast<const Recipe>(g.recipe(name(), key));
    if (!recipe) {
      recipe = std::make_shared<Recipe>(make_recipe(g, run));
      g.store_recipe(name(), key, recipe);
      if (!recipe->slopes.ok) log(2, "time-tile: %s", recipe->slopes.why);
    }
    const Schedule& s = recipe->schedule;
    if (s.split < 0 || s.launches < kMinLaunches) return 0;
    const std::span<const Id> nodes = run.first(s.launches);

    double plain = 0;
    bool plain_known = true;
    auto a = std::make_unique<TimeTileAction>();
    a->recipe = recipe;
    size_t bytes = 0;
    for (Id i : nodes) {
      const PendingGraph::Node& n = g.node(i);
      a->launches.push_back({&n.op->launch, n.fp});
      a->threads += n.op->launch.launch.nblocks * n.op->launch.launch.threads_per_block;
      const double ns = planner::plain_cost(*n.op);
      plain += ns;
      plain_known &= ns > 0;
    }
    for (const ConcreteAccess& x : g.node(nodes[0]).fp->accesses) bytes = std::max(bytes, x.hull.size());
    a->record = planner::measured("time-tile.action", g.signature(nodes), plain_known ? plain : 0);
    if (a->record->loses()) return 0;
    // Before there is a measurement: launches that stream through memory gain about as much as they are deep, up to what the arithmetic costs; launches that
    // fit in the cache save their forks and joins.
    const bool streams = bytes > size_t(cpu().l2) * rt::num_slots();
    a->est_ns = a->record->expected(plain_known ? plain * (streams ? 0.4 : 0.9) : 0);
    if (log_enabled(3)) log(3, "time-tile: %s", a->info().detail.c_str());
    return g.replace(nodes, std::move(a)) == GW_OK ? nodes.size() : 0;
  }
};

}  // namespace

std::unique_ptr<planner::Pass> make_time_tile_pass() { return std::make_unique<TimeTile>(); }

}  // namespace gw::timetile
