// timetile.cpp - the pass: finds runs of launches that repeat over the same iteration space, and runs them tile by tile through time.
//
// Tier 1: unmodified Box entries on trapezoids (trapezoids.h). Any mix of kernels whose dependences have bounded distances.
// Tier 2: one stencil that swaps two buffers is computed with temporal vectors (vector_tiles.h), once the code for it has been compiled in the background.
// Both are exact: every thread of every launch computes the same bits as in a launch of its own, after everything it depends on.
#include "timetile/timetile.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <unordered_map>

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
#include "timetile/vector_tiles.h"

namespace gw::timetile {
namespace {

using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using planner::Measured;
using planner::PendingGraph;
using Id = PendingGraph::Id;

constexpr uint32_t kMaxLaunches = 128;       // planned together, tier 1
constexpr uint32_t kMaxVectorLaunches = 512; // tier 2
constexpr uint32_t kMinLaunches = 4;

rt::Counter g_tiled("timetile.launches");
rt::Counter g_vectors("timetile.vector_launches");

// What is known about a sequence of launches with a given signature. Holds no addresses.
struct Recipe {
  Slopes slopes;
  Schedule schedule;
};

rt::Fault run_one_by_one(std::span<const LaunchRef> launches, planner::ExecEnv& env) {
  for (const LaunchRef& l : launches) if (const rt::Fault f = planner::run_launch(*l.op, l.fp, env)) return f;
  return rt::kNoFault;
}
uint32_t contracts_of(std::span<const LaunchRef> launches) {
  uint32_t used = 0;
  for (const LaunchRef& l : launches) used |= l.op->plan->contract;
  return used;
}

class TrapezoidAction final : public planner::Action {
 public:
  std::vector<LaunchRef> launches;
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
    i.used_contract = contracts_of(launches);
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
      if (!choice.ok() || !choice->v[0]->box) return run_one_by_one(launches, env);
      r.variants[k] = choice->v[0];
      frame = std::max(frame, r.variants[k]->traits.frame_bytes(op.launch.threads_per_block, threads_per_call));
    }
    if (rt::reserve_worker_memory(0, frame, 0) != GW_OK) return run_one_by_one(launches, env);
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
    const TrapezoidAction* action;
    std::vector<const jit::Variant*> variants;
    bool inverted;
  };

  static void run_tiles(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    const TrapezoidAction& a = *r.action;
    WorkerCtx* w = &rt::worker_ctx(slot);
    for (uint32_t t = begin; t < end; t++) {
      for_parts(a.recipe->schedule, a.recipe->slopes, t, r.inverted, [&](uint32_t k, const Box3& part) {
        const GwLaunch& launch = a.launches[k].op->launch;
        GwBox box;
        if (planner::clip(part, launch, &box)) planner::run_box(*r.variants[k], launch, w, box);
      });
    }
  }
};

// One launch of a recorded loop with everything it needs. Does not move.
struct LoopItem {
  planner::LoopLaunch launch;
  ConcreteFootprint fp;
};

class VectorAction final : public planner::Action {
 public:
  // The first launch, and those that the vector tiles leave over: one or two updates at the end.
  LaunchRef first;
  std::vector<LaunchRef> last;
  PingPong buffers;                          // buffers.launches: all of them
  std::shared_ptr<const StencilCode> code;
  std::unique_ptr<TrapezoidAction> rest;     // does `last` in one pass over memory; null: they run one by one
  std::shared_ptr<Measured> record;
  double est_ns = 0;
  uint64_t threads = 0;
  // For a recorded loop: its two launches, which `first` and `last` point to.
  std::unique_ptr<std::array<LoopItem, 2>> storage;

  planner::ActionInfo info() const override {
    planner::ActionInfo i;
    i.pass = "time-tile";
    i.backend = "temporal-vectors";
    i.detail = std::to_string(buffers.launches) + " launches of a stencil of radius " + std::to_string(code->stencil().radius) + ", 32 at a time";
    i.threads = threads;
    i.est_ns = est_ns;
    i.used_contract = first.op->plan->contract;
    return i;
  }

  rt::Fault run(planner::ExecEnv& env) override {
    if (const gwResult r = rt::reserve_worker_memory(0, 0, vector_scratch_bytes(buffers, code->stencil())); r != GW_OK) return rt::fault_trap(r);
    const jit::LaunchPlan& plan = *first.op->plan;
    std::vector<float> uniforms;
    for (const Slot& s : plan.info->slots) {
      const uint64_t bits = s.source == Slot::Param && s.kind == ParamKind::Float ? load_slot(s, first.op->launch.params, {}) : 0;
      float v;
      std::memcpy(&v, &bits, sizeof v);
      uniforms.push_back(v);
    }
    const uint32_t n = vector_updates(buffers.updates());
    const uint64_t t0 = now_ns();
    if (const rt::Fault f = run_vector_tiles(buffers, n, code->stencil(), code->rows(), uniforms.data(), plan.mxcsr)) return f;
    if (const rt::Fault f = rest ? rest->run(env) : run_one_by_one(last, env)) return f;
    record->record(double(now_ns() - t0));
    g_vectors.add(n * buffers.per_update);
    return rt::kNoFault;
  }
};

class TimeTile final : public planner::Pass {
 public:
  const char* name() const override { return "time-tile"; }
  int order() const override { return planner::kOrderTimeTile; }
  uint32_t contracts() const override { return GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC; }
  uint32_t min_launches() const override { return kMinLaunches; }
  void forget_kernel(const jit::Kernel*) override {
    StencilCode::wait_for_builds();
    codes_.clear();
  }

  bool run(PendingGraph& g) override {
    constexpr int kMaxFailures = 4;          // a window full of launches that cannot be tiled must not cost much
    bool changed = false;
    for (Id i = 0, failures = 0; i < g.size() && failures < kMaxFailures; i++) {
      if (g.node(i).op->kind == rt::OpKind::LaunchLoop && worth_expanding(g, i)) {
        if (propose_loop(g, i)) {
          changed = true;
          continue;
        }
        if (g.expand(i, kMaxLaunches) != GW_OK) continue;
      }
      if (!suitable(g.node(i))) continue;
      const std::vector<Id> run = find_run(g, i);
      if (run.size() < kMinLaunches) continue;
      const size_t done = propose(g, run);
      changed |= done > 0;
      if (done) i = run[done - 1];
      else failures++;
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
    for (Id i = first + 1; i < g.size() && run.size() < kMaxVectorLaunches; i++) {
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

  // ---- tier 2 ----

  std::shared_ptr<StencilCode> code_for(const PingPong& p, std::span<const LaunchRef> two) {
    constexpr size_t kMaxCodes = 256;
    if (codes_.size() >= kMaxCodes && !codes_.count(p.key)) codes_.clear();
    std::shared_ptr<StencilCode>& code = codes_[p.key];
    if (!code) code = std::make_shared<StencilCode>();
    code->build(two, p);
    return code;
  }

  // ---- proposing ----

  // Times and records shared by both tiers.
  struct Estimate {
    double plain_ns = 0;                     // of the launches one by one; 0: not known
    uint64_t threads = 0;
  };
  static Estimate estimate(const PendingGraph& g, std::span<const Id> nodes) {
    Estimate e;
    bool known = true;
    for (Id i : nodes) {
      const rt::Op& op = *g.node(i).op;
      e.threads += op.launch.launch.nblocks * op.launch.launch.threads_per_block;
      const double ns = planner::plain_cost(op);
      e.plain_ns += ns;
      known &= ns > 0;
    }
    if (!known) e.plain_ns = 0;
    return e;
  }

  // Tiles for the first launches of the run, as many as they can hold. Null if that is not possible or known to be slow.
  std::unique_ptr<TrapezoidAction> trapezoids(PendingGraph& g, std::span<const Id> run, uint32_t min_launches) {
    run = run.first(std::min<size_t>(run.size(), kMaxLaunches));
    const uint64_t key = g.signature(run);
    auto recipe = std::static_pointer_cast<const Recipe>(g.recipe(name(), key));
    if (!recipe) {
      recipe = std::make_shared<Recipe>(make_recipe(g, run));
      g.store_recipe(name(), key, recipe);
      if (!recipe->slopes.ok) log(2, "time-tile: %s", recipe->slopes.why);
    }
    const Schedule& s = recipe->schedule;
    if (s.split < 0 || s.launches < min_launches) return nullptr;
    const std::span<const Id> nodes = run.first(s.launches);
    const Estimate e = estimate(g, nodes);
    auto a = std::make_unique<TrapezoidAction>();
    a->recipe = recipe;
    a->threads = e.threads;
    a->launches = references(g, nodes);
    a->record = planner::measured("time-tile.trapezoids", g.signature(nodes), e.plain_ns);
    if (a->record->loses()) return nullptr;
    // Before there is a measurement: launches that stream through memory gain about as much as they are deep, up to what the arithmetic costs; launches that
    // fit in the cache save their forks and joins.
    size_t bytes = 0;
    for (const ConcreteAccess& x : a->launches[0].fp->accesses) bytes = std::max(bytes, x.hull.size());
    const bool streams = bytes > size_t(cpu().l2) * rt::num_slots();
    a->est_ns = a->record->expected(e.plain_ns * (streams ? 0.4 : 0.9));
    return a;
  }

  // Everything but `last` and `rest`. Null unless the code is ready and may be used. set: the nodes to be replaced.
  std::unique_ptr<VectorAction> vectors(PendingGraph& g, std::span<const Id> set, std::span<const LaunchRef> two, const PingPong& p, const Estimate& e) {
    std::shared_ptr<const StencilCode> code = code_for(p, two);
    if (!code->ready() || !buffers_fit(p, code->stencil())) return nullptr;
    auto a = std::make_unique<VectorAction>();
    a->record = planner::measured("time-tile.vectors", g.signature(set), e.plain_ns);
    if (a->record->loses()) return nullptr;
    a->first = two[0];
    a->buffers = p;
    a->code = std::move(code);
    a->threads = e.threads;
    a->est_ns = a->record->expected(e.plain_ns * 0.15);
    if (log_enabled(3)) log(3, "time-tile: %s", a->info().detail.c_str());
    return a;
  }

  // A recorded loop that does nothing but swap two buffers is replaced as a whole, however long it is.
  bool propose_loop(PendingGraph& g, Id id) {
    const rt::LaunchLoop& loop = *g.node(id).op->loop;
    const uint64_t launches = loop.iters * loop.reps * 2;
    if (loop.period != 2 || launches > (1u << 30)) return false;
    for (uint32_t k = 0; k < 2; k++) for (uint32_t w = 0; w < loop.body[k].nwords; w++) if (loop.body[k].stride[w]) return false;
    auto body = std::make_unique<std::array<LoopItem, 2>>();
    LaunchRef two[2];
    for (uint32_t k = 0; k < 2; k++) {
      LoopItem& l = (*body)[k];
      l.launch.set(loop, 0, k);
      const jit::LaunchPlan& plan = *l.launch.op.plan;
      std::vector<uint64_t> slots(plan.info->slots.size());
      load_slots(*plan.info, l.launch.params, plan.globals, slots.data());
      planner::footprint_of_plan(l.launch.op, slots.data(), &l.fp);
      two[k] = {&l.launch.op, &l.fp, plan.kernel};
      if (!l.fp.known || !l.fp.order_free) return false;
    }
    std::vector<LaunchRef> refs;
    for (uint64_t k = 0; k < std::min<uint64_t>(launches, 64); k++) refs.push_back(two[k % 2]);
    std::optional<PingPong> p = find_ping_pong(refs);
    if (!p) return false;
    p->launches = uint32_t(launches);
    const Estimate e{planner::plain_cost(*g.node(id).op), launches * two[0].op->launch.nblocks * two[0].op->launch.threads_per_block};
    auto a = vectors(g, std::span(&id, 1), two, *p, e);
    if (!a) return false;
    for (uint32_t k = vector_updates(p->updates()) * p->per_update; k < p->launches; k++) a->last.push_back(two[k % 2]);
    a->storage = std::move(body);
    return g.replace(std::span(&id, 1), std::move(a)) == GW_OK;
  }

  static std::vector<LaunchRef> references(const PendingGraph& g, std::span<const Id> nodes) {
    std::vector<LaunchRef> r;
    for (Id i : nodes) r.push_back({&g.node(i).op->launch, g.node(i).fp, g.node(i).kernel});
    return r;
  }

  // Replaces launches at the start of the run. Returns the length of the part that has been dealt with; 0 if nothing was replaced.
  size_t propose(PendingGraph& g, std::span<const Id> run) {
    const std::vector<LaunchRef> refs = references(g, run);
    for (size_t at = 0; at < std::min<size_t>(run.size(), 8); at++) {  // other launches may come first: initial values, for example
      const std::optional<PingPong> p = find_ping_pong(std::span(refs).subspan(at));
      if (!p) continue;
      const std::span<const Id> nodes = run.subspan(at, p->launches);
      auto a = vectors(g, nodes, std::span(refs).subspan(at, 2), *p, estimate(g, nodes));
      if (!a) break;
      const uint32_t n = vector_updates(p->updates()) * p->per_update;
      a->last.assign(refs.begin() + ptrdiff_t(at + n), refs.begin() + ptrdiff_t(at + p->launches));
      if (a->last.size() >= 2) a->rest = trapezoids(g, nodes.subspan(n), uint32_t(a->last.size()));
      if (g.replace(nodes, std::move(a)) != GW_OK) break;
      if (at >= kMinLaunches) propose_trapezoids(g, run.first(at));
      return at + p->launches;
    }
    return propose_trapezoids(g, run);
  }
  size_t propose_trapezoids(PendingGraph& g, std::span<const Id> run) {
    auto a = trapezoids(g, run, kMinLaunches);
    if (!a) return 0;
    const size_t n = a->launches.size();
    if (log_enabled(3)) log(3, "time-tile: %s", a->info().detail.c_str());
    return g.replace(run.first(n), std::move(a)) == GW_OK ? n : 0;
  }

  std::unordered_map<std::string, std::shared_ptr<StencilCode>> codes_;  // by PingPong::key. Only the leader touches it
};

}  // namespace

std::unique_ptr<planner::Pass> make_time_tile_pass() { return std::make_unique<TimeTile>(); }

}  // namespace gw::timetile
