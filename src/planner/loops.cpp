// loops.cpp - recorded launch loops, run as a whole instead of launch by launch.
//
// A LaunchLoop is thousands of launches that the host program would otherwise pay for one by one. Three schedules, each inside a single region:
//
//   by iterations   Iterations do not touch each other's data: workers share the iterations, and each runs its launches from the first to the last repetition.
//   by tiles        All launches of all iterations agree on which thread touches what: workers share the threads, and each tile runs through the whole
//                   loop before the next one is started. A thousand updates of an array become one pass over it.
//   in sequence     Always legal. Launch after launch, either on one worker, or split over a team that meets at a barrier after each launch.
//
// Legality of the first two is shown for all iterations at once (loop_facts.h). Which one runs is decided when it is time to run, because only then
// the cost of the launches is known.
#include <algorithm>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "planner/knowledge.h"
#include "planner/loop_facts.h"
#include "planner/passes.h"
#include "planner/plain.h"
#include "planner/tiles.h"
#include "planner/window.h"
#include "runtime/pool.h"

namespace gw::planner {
namespace {

using Id = PendingGraph::Id;

constexpr double kChunkNs = 10000;
constexpr uint64_t kWarmupIterations = 16;   // at most: run launch by launch until the tuner knows the kernels and has chosen their variants
constexpr double kTeamMaxNs = 200'000;       // of one core. Longer launches are better off with the plain path, which balances them

// A contiguous part of the loop: iterations [first, last) of `reps` repetitions.
struct Part {
  uint64_t first, last, reps;
};

class LoopAction final : public Action {
 public:
  LoopAction(const rt::LaunchLoop& loop, LoopFacts facts, std::shared_ptr<Measured> record, double plain_ns)
      : loop_(loop), facts_(std::move(facts)), record_(std::move(record)), plain_ns_(plain_ns) {
    uint64_t threads = 0;
    bool boxes = facts_.known;
    std::vector<analysis::ConcreteAccess> accesses;
    uint32_t full[3] = {1, 1, 1};
    for (uint32_t k = 0; k < loop.period; k++) {
      const jit::LaunchPlan& plan = *loop.body[k].plan;
      threads += plan.grid.count() * plan.block.count();
      boxes &= plan.info->gid_only && plan.info->free_iteration_space();
      for (int a = 0; a < 3; a++) full[a] = std::max(full[a], plan.grid[a] * plan.block[a]);
      if (facts_.known) accesses.insert(accesses.end(), facts_.body[k].fp.accesses.begin(), facts_.body[k].fp.accesses.end());
    }
    threads_ = threads * loop.iters * loop.reps;
    const bool may_cut[3] = {facts_.threads.zero(0), facts_.threads.zero(1), facts_.threads.zero(2)};
    if (boxes) {
      tiles_ = cut_tiles(full, may_cut, accesses);
      refine(&tiles_, may_cut, 4 * rt::num_slots());
    }
  }

  ActionInfo info() const override {
    ActionInfo i;
    i.pass = "loops";
    i.backend = "loop";
    i.detail = std::to_string(loop_.period) + " launches, " + std::to_string(loop_.iters) + " iterations, " + std::to_string(loop_.reps) + " repetitions" +
               (facts_.iterations_independent ? ", independent iterations" : "") + (tiles_.size() > 1 ? ", tiles" : "");
    i.threads = threads_;
    i.est_ns = record_->expected(plain_ns_ * 0.9);
    for (uint32_t k = 0; k < loop_.period; k++) i.used_contract |= loop_.body[k].plan->contract;
    return i;
  }

  rt::Fault run(ExecEnv& env) override {
    const uint64_t t0 = now_ns();
    uint64_t done = 0;               // iterations of the first repetition
    while (done < std::min(loop_.iters, kWarmupIterations) && !kernels_known()) {
      if (const rt::Fault f = run_plain({done, done + 1, 1}, env)) return f;
      done++;
    }
    if (const rt::Fault f = run_part({done, loop_.iters, 1}, env)) return f;
    if (const rt::Fault f = run_part({0, loop_.iters, loop_.reps - 1}, env)) return f;
    record_->record(double(now_ns() - t0));
    return rt::kNoFault;
  }

 private:
  struct alignas(64) Step {          // a launch of the body in worker scratch; its parameters follow the iteration
    char params[GW_FAST_WORDS * 8 + 64];
    GwLaunch launch;
  };
  struct Region {                    // plain data: guest code may unwind the functions that use it
    const LoopAction* action;
    Part part;
    uint64_t per_chunk;              // iterations or tiles
    const jit::Variant* v[rt::LaunchLoop::kMaxPeriod];
  };

  // Smaller tiles, so that every worker gets some. Not below a few vectors.
  static void refine(Tiles* t, const bool may_cut[3], uint32_t want) {
    constexpr uint32_t kMinRow = 256;
    for (int k = 2; k >= 0; k--) {
      while (may_cut[k] && t->size() < want && t->step[k] >= (k == 0 ? 2 * kMinRow : 2)) {
        t->step[k] = k == 0 ? (t->step[k] / 2 + 63) & ~63u : (t->step[k] + 1) / 2;
        t->count[k] = (t->full[k] + t->step[k] - 1) / t->step[k];
      }
    }
  }

  bool kernels_known() const {
    LoopLaunch l;
    for (uint32_t k = 0; k < loop_.period; k++) {
      l.set(loop_, 0, k);
      const jit::PlanClass& c = *l.op.plan->cls;
      // The tuner counts choices, and a loop makes one for all its launches. Without this a race would last for hundreds of loops, all of them run by the
      // variant that was there first, which is the interpreter.
      const bool racing = c.tuning.load(std::memory_order_acquire) == 1;
      if (!c.best.load() || racing || !jit::estimate(*l.op.plan, l.op.launch).trusted) return false;
    }
    return true;
  }

  rt::Fault run_plain(const Part& p, ExecEnv& env) const {
    LoopLaunch l;
    for (uint64_t r = 0; r < p.reps; r++) {
      for (uint64_t i = p.first; i < p.last; i++) {
        for (uint32_t k = 0; k < loop_.period; k++) {
          l.set(loop_, i, k);
          if (const rt::Fault f = run_launch(l.op, nullptr, env)) return f;
        }
      }
    }
    return rt::kNoFault;
  }

  // One variant per launch of the body, good for all iterations. False if there is none.
  bool choose(ExecEnv& env, bool boxes, Region* r, size_t* frame, size_t* shared) const {
    LoopLaunch l;
    for (uint32_t k = 0; k < loop_.period; k++) {
      l.set(loop_, 0, k);
      const jit::LaunchPlan& plan = *l.op.plan;
      const auto choice = env.tuner.choose(*l.op.plan, l.op.launch, facts_.known ? &facts_.body[k].fp : nullptr, jit::kBlocks | (boxes ? jit::kBox : 0u));
      if (!choice.ok()) return false;
      // Guards were checked for iteration 0. They hold for the others if nothing changes.
      const bool same_every_time = facts_.known && !facts_.body[k].params_move;
      const jit::Variant* v = choice->v[0];
      if (!same_every_time && !v->traits.guards.empty()) v = plan.cls->best.load();
      if (!v || (boxes && !v->box)) return false;
      r->v[k] = v;
      const uint64_t threads = boxes ? tiles_.threads() : l.op.launch.nblocks * l.op.launch.threads_per_block;
      *frame = std::max(*frame, v->traits.frame_bytes(l.op.launch.threads_per_block, threads));
      *shared = std::max<size_t>(*shared, l.op.launch.shared_bytes);
    }
    return true;
  }

  rt::Fault run_part(const Part& p, ExecEnv& env) const {
    const uint64_t iters = p.last - p.first;
    if (!iters || !p.reps) return rt::kNoFault;
    const uint32_t slots = rt::num_slots();
    double body_ns = 0;              // of one core, for one iteration
    bool trusted = true;
    LoopLaunch l;
    for (uint32_t k = 0; k < loop_.period; k++) {
      l.set(loop_, p.first, k);
      const jit::Estimate e = jit::estimate(*l.op.plan, l.op.launch);
      body_ns += e.ns;
      trusted &= e.trusted;
    }
    const double total_ns = body_ns * double(iters) * double(p.reps), launch_ns = body_ns / loop_.period;
    rt::RegionOptions opt;
    opt.mxcsr = loop_.body[0].plan->mxcsr;
    static Region r;                 // one leader at a time; not on the stack, see run.cpp
    r.action = this;
    r.part = p;
    size_t frame = 0, shared = 0;
    const auto reserve = [&] { return rt::reserve_worker_memory(shared, frame, loop_.period * sizeof(Step)) == GW_OK; };
    const auto open_region = [&](uint64_t items, double items_ns, rt::RegionFn fn) {
      double chunks = trusted ? items_ns / kChunkNs : 32.0 * slots;
      chunks = std::clamp(chunks, 1.0, 256.0 * slots);
      r.per_chunk = std::max<uint64_t>(1, (items + uint64_t(chunks) - 1) / uint64_t(chunks));
      const uint32_t n = uint32_t((items + r.per_chunk - 1) / r.per_chunk);
      if (slots == 1 || n == 1 || (trusted && total_ns < rt::parallel_threshold_ns())) return rt::run_inline(n, fn, &r, opt);
      return rt::parallel_for(n, 1, fn, &r, opt);
    };

    // Tiles pay when an array does not fit the cache or there are too few iterations to share out. Otherwise whole launches have less overhead.
    const bool many_iterations = facts_.iterations_independent && iters >= 4 * slots;
    if (tiles_.size() > 1 && !(many_iterations && launch_bytes() <= cpu().l2 / 2) && choose(env, true, &r, &frame, &shared) && reserve()) {
      return open_region(tiles_.size(), total_ns, run_tiles);
    }
    if (facts_.iterations_independent && iters > 1 && (many_iterations || launch_ns < kTeamMaxNs) && choose(env, false, &r, &frame, &shared) && reserve()) {
      return open_region(iters, total_ns, run_iterations);
    }
    if (trusted && launch_ns < kTeamMaxNs && choose(env, false, &r, &frame, &shared) && reserve()) {
      const bool alone = slots == 1 || launch_ns < rt::parallel_threshold_ns() / 2;
      if (alone) return rt::run_inline(1, run_in_sequence, &r, opt);
      return rt::run_team(slots, run_as_team, &r, opt);
    }
    return run_plain(p, env);
  }

  // Most bytes that one launch of the body touches through a single access.
  size_t launch_bytes() const {
    size_t most = 0;
    for (const LoopFacts::Item& item : facts_.body) for (const analysis::ConcreteAccess& a : item.fp.accesses) most = std::max(most, a.hull.size());
    return most;
  }

  // ---- region functions

  static Step* steps_of(const Region& r, WorkerCtx* w) {
    const rt::LaunchLoop& loop = r.action->loop_;
    Step* steps = reinterpret_cast<Step*>(w->scratch);
    for (uint32_t k = 0; k < loop.period; k++) {
      const jit::LaunchPlan& plan = *loop.body[k].plan;
      std::memset(steps[k].params, 0, sizeof steps[k].params);
      steps[k].launch = launch_of(plan, steps[k].params);
    }
    return steps;
  }
  static void move_to(const rt::LaunchLoop::Item& item, uint64_t iter, char* params) {
    for (uint32_t w = 0; w < item.nwords; w++) {
      const uint64_t v = item.first[w] + iter * uint64_t(item.stride[w]);
      std::memcpy(params + 8 * w, &v, 8);
    }
  }

  static void run_tiles(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    const LoopAction& a = *r.action;
    WorkerCtx* w = &rt::worker_ctx(slot);
    Step* steps = steps_of(r, w);
    const uint64_t last = std::min(a.tiles_.size(), end * r.per_chunk);
    for (uint64_t t = begin * r.per_chunk; t < last; t++) {
      const Box3 tile = a.tiles_.box(t);
      for (uint64_t rep = 0; rep < r.part.reps; rep++) {
        for (uint64_t i = r.part.first; i < r.part.last; i++) {
          for (uint32_t k = 0; k < a.loop_.period; k++) {
            GwBox box;
            if (!clip(tile, steps[k].launch, &box)) continue;
            move_to(a.loop_.body[k], i, steps[k].params);
            run_box(*r.v[k], steps[k].launch, w, box);
          }
        }
      }
    }
  }

  static void run_iterations(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    const uint64_t first = r.part.first + begin * r.per_chunk;
    run_range(r, first, std::min(r.part.last, r.part.first + end * r.per_chunk), slot);
  }
  static void run_in_sequence(void* ctx, uint32_t, uint32_t, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    run_range(r, r.part.first, r.part.last, slot);
  }
  static void run_range(const Region& r, uint64_t first, uint64_t last, uint32_t slot) {
    const rt::LaunchLoop& loop = r.action->loop_;
    WorkerCtx* w = &rt::worker_ctx(slot);
    Step* steps = steps_of(r, w);
    for (uint64_t rep = 0; rep < r.part.reps; rep++) {
      for (uint64_t i = first; i < last; i++) {
        for (uint32_t k = 0; k < loop.period; k++) {
          move_to(loop.body[k], i, steps[k].params);
          run_blocks(*r.v[k], steps[k].launch, w, 0, steps[k].launch.nblocks);
        }
      }
    }
  }

  static void run_as_team(void* ctx, uint32_t rank, uint32_t ranks, rt::Team& team) {
    const Region& r = *static_cast<Region*>(ctx);
    const rt::LaunchLoop& loop = r.action->loop_;
    WorkerCtx* w = &rt::worker_ctx(rt::current_slot());
    Step* steps = steps_of(r, w);
    for (uint64_t rep = 0; rep < r.part.reps; rep++) {
      for (uint64_t i = r.part.first; i < r.part.last; i++) {
        for (uint32_t k = 0; k < loop.period; k++) {
          move_to(loop.body[k], i, steps[k].params);
          const uint64_t n = steps[k].launch.nblocks, begin = n * rank / ranks, end = n * (rank + 1) / ranks;
          if (begin < end) run_blocks(*r.v[k], steps[k].launch, w, begin, end);
          team.wait(rank);
        }
      }
    }
  }

  const rt::LaunchLoop& loop_;       // owned by the log until the operation retires
  LoopFacts facts_;
  Tiles tiles_;
  std::shared_ptr<Measured> record_;
  double plain_ns_;
  uint64_t threads_ = 0;
};

class Loops final : public Pass {
 public:
  const char* name() const override { return "loops"; }
  int order() const override { return kOrderLoops; }
  uint32_t min_launches() const override { return 2; }

  bool run(PendingGraph& g) override {
    bool changed = false;
    for (Id i = 0; i < g.size(); i++) {
      const PendingGraph::Node& n = g.node(i);
      if (n.op->kind != rt::OpKind::LaunchLoop || n.state != PendingGraph::State::Pending || n.fence || !suitable(*n.op->loop)) continue;
      const Id one[1] = {i};
      const double plain = plain_cost(*n.op);
      const auto record = measured(name(), g.signature(one), plain);
      if (record->loses()) continue;
      changed |= g.replace(one, std::make_unique<LoopAction>(*n.op->loop, facts_about(*n.op->loop), record, plain)) == GW_OK;
    }
    return changed;
  }

 private:
  static bool suitable(const rt::LaunchLoop& loop) {
    if (!loop.period || !loop.iters || !loop.reps || loop.period * loop.iters * loop.reps < 2) return false;
    for (uint32_t k = 0; k < loop.period; k++) {
      const jit::LaunchPlan& plan = *loop.body[k].plan;
      if (plan.info->may_spin || plan.info->host_visible_effects || plan.mxcsr != loop.body[0].plan->mxcsr) return false;
    }
    return true;
  }
};

}  // namespace

std::unique_ptr<Pass> make_loops_pass() { return std::make_unique<Loops>(); }

}  // namespace gw::planner
