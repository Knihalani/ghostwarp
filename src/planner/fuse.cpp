// fuse.cpp - several launches as one: tile by tile, so that what one writes is still in L1 when the next one reads it.
//
// Legality. For every pair of launches of a group and every pair of their accesses that must keep an order, the threads that meet have the same global
// id along the axes that are cut (distance.h finds all of them from addresses). Then tiles do not depend on each other, and inside a tile the launches run in the order
// in which they were submitted. Each launch must have independent threads itself.
//
// Temporaries. An array that is written before it is read, tile for tile, and that nobody can see after the group (it is freed or overwritten later in the window) is
// not written to memory at all: the launches get a pointer to a few kilobytes of worker scratch instead. That is legal only for slots that the kernel uses for nothing but the
// accesses in its footprint (KernelSummary::rebasable).
//
// Joint code. If the threads that meet have the same id along all axes, and the group comes back, one kernel that does everything thread by thread is compiled in
// the background (joint_launch.h). It and the tiles are timed against each other, and the faster one stays.
#include <algorithm>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "planner/distance.h"
#include "planner/joint_launch.h"
#include "planner/knowledge.h"
#include "planner/passes.h"
#include "planner/plain.h"
#include "planner/tiles.h"
#include "planner/window.h"
#include "runtime/arena.h"
#include "runtime/pool.h"
#include "runtime/trace.h"

namespace gw::planner {
namespace {

using Id = PendingGraph::Id;
using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using analysis::Mode;
using rt::OpKind;

constexpr size_t kMaxGroup = 64;             // launches
constexpr size_t kMaxArrays = 96;            // distinct access patterns
constexpr uint32_t kLookahead = 128;         // operations searched for further members
constexpr size_t kScratchPhase = 512;        // scratch copies keep the address modulo this, so alignment guards of variants stay true
constexpr double kChunkNs = 10000;

rt::Counter g_privatised("fuse.scratch_arrays");
rt::Counter g_fallbacks("fuse.fallbacks");

// One way of touching memory, shared by all accesses with the same geometry.
struct Pattern {
  ConcreteAccess access;
  bool reads = false, writes = false;
};

// What is kept under the signature of a group.
struct Recipe {
  Measured tiles;
  std::shared_ptr<JointLaunch> joint = std::make_shared<JointLaunch>();

  void set_plain(double ns) { if (ns > 0) tiles.plain_ns = joint->record.plain_ns = ns; }
  bool use_joint() const {
    constexpr uint64_t kTrials = 3;
    if (!joint->ready() || joint->record.loses()) return false;
    return joint->record.runs < kTrials || joint->record.best_ns <= tiles.best_ns;
  }
  bool loses() const { return tiles.loses() && !use_joint(); }
  double expected(double guess) const { return use_joint() ? joint->record.expected(tiles.expected(guess)) : tiles.expected(guess); }
};

struct Member {
  Id id;
  const PendingGraph::Node* node;
};

bool covers(const Box3& outer, const Box3& inner) {
  for (int k = 0; k < 3; k++) if (outer.lo[k] > inner.lo[k] || outer.hi[k] < inner.hi[k]) return false;
  return true;
}

uint32_t extent(const PendingGraph::Node& n, int axis) { return n.op->launch.launch.grid[axis] * n.op->launch.launch.block[axis]; }

// An array that lives in scratch: all pointer slots that lead into it move by the same distance, which depends on the tile.
struct Temporary {
  Range allocation;
  std::vector<ConcreteAccess> accesses;      // all of the group; their strides are equal
  size_t span = 0;                           // most bytes a tile touches
  size_t offset = 0;                         // place in the worker's scratch
  int first = 0, last = 0;                   // launches between which it holds data
};

// ---- the action -----------------------------------------------------------------------------------------------------------

class FusedAction final : public Action {
 public:
  struct Launch {
    const rt::LaunchOp* op;
    const ConcreteFootprint* fp;
    jit::Kernel* kernel;
    std::vector<std::pair<uint32_t, uint32_t>> moved;  // (offset of a pointer in the parameter block, index of the temporary)
  };

  std::vector<Launch> launches;
  std::vector<Temporary> temporaries;
  Tiles tiles;
  size_t scratch_bytes = 0;
  double est_ns = 0;
  uint64_t threads = 0;
  std::shared_ptr<Recipe> recipe;
  bool same_thread_only = false;             // no dependence leads from one thread to another: joint code is legal

  ActionInfo info() const override {
    ActionInfo i;
    i.pass = "fuse";
    i.backend = "fused";
    i.detail = std::to_string(launches.size()) + " launches in tiles of " + std::to_string(tiles.step[0]) + "x" + std::to_string(tiles.step[1]) + "x" + std::to_string(tiles.step[2]) + ", " +
               std::to_string(temporaries.size()) + " arrays in scratch";
    i.threads = threads;
    i.est_ns = est_ns;
    for (const Launch& l : launches) i.used_contract |= l.op->plan->contract;
    return i;
  }

  rt::Fault run(ExecEnv& env) override {
    if (!same_thread_only) return run_tiles(env);
    std::vector<JointPart> parts;
    for (const Launch& l : launches) parts.push_back({l.op, l.fp, l.kernel});
    if (recipe->use_joint()) return recipe->joint->run(parts, env);
    if (recipe->tiles.runs.load() == kRunsBeforeJoint) {
      std::vector<Range> dead;
      for (const Temporary& t : temporaries) dead.push_back(t.allocation);
      JointSpec spec;
      if (describe_joint(parts, dead, &spec)) recipe->joint->build(parts, std::move(spec));
    }
    return run_tiles(env);
  }

 private:
  static constexpr uint64_t kRunsBeforeJoint = 2;  // a group that never comes back is not worth compiling for

  rt::Fault run_tiles(ExecEnv& env) {
    Region r;
    r.action = this;
    r.variants.resize(launches.size());
    size_t frame = 0;
    for (size_t i = 0; i < launches.size(); i++) {
      const Launch& l = launches[i];
      auto c = env.tuner.choose(*l.op->plan, l.op->launch, l.fp, jit::kBlocks | jit::kBox);
      // Tiles need the Box entry. An interpreter does not have one, and code that counts on the value of a pointer cannot work in scratch.
      if (!c.ok() || !c->v[0]->box || pins_a_moved_pointer(*c->v[0], l)) return run_one_by_one(env);
      r.variants[i] = c->v[0];
      frame = std::max(frame, c->v[0]->traits.frame_bytes(l.op->launch.threads_per_block, tiles.threads()));
    }
    r.records = scratch_bytes;
    const size_t scratch = kScratchPhase + scratch_bytes + launches.size() * sizeof(Record);
    if (rt::reserve_worker_memory(0, frame, scratch) != GW_OK) return run_one_by_one(env);

    const uint32_t slots = rt::num_slots();
    double chunks = est_ns > 0 ? est_ns * slots / kChunkNs : 16.0 * slots;
    chunks = std::clamp(chunks, double(slots), 256.0 * slots);
    r.tiles_per_chunk = std::max<uint64_t>(1, (tiles.size() + uint64_t(chunks) - 1) / uint64_t(chunks));
    const uint32_t nchunks = uint32_t((tiles.size() + r.tiles_per_chunk - 1) / r.tiles_per_chunk);
    rt::RegionOptions opt;
    opt.mxcsr = launches[0].op->plan->mxcsr;
    const uint64_t t0 = now_ns();
    const bool alone = slots == 1 || (est_ns > 0 && est_ns * slots < rt::parallel_threshold_ns());
    const rt::Fault f = alone ? rt::run_inline(nchunks, run_chunks, &r, opt) : rt::parallel_for(nchunks, 1, run_chunks, &r, opt);
    if (!f) recipe->tiles.record(double(now_ns() - t0));
    return f;
  }

  // Per worker and launch, in scratch: a private parameter block whose pointers follow the tile.
  struct alignas(64) Record {
    char params[256 + 64];
    GwLaunch launch;
  };
  struct Region {
    const FusedAction* action;
    std::vector<const jit::Variant*> variants;
    size_t records;                          // offset in scratch
    uint64_t tiles_per_chunk;
  };

  // The first address of the worker's scratch with phase 0.
  static uintptr_t scratch_of(const WorkerCtx& w) { return (uintptr_t(w.scratch) + kScratchPhase - 1) & ~uintptr_t(kScratchPhase - 1); }

  static bool pins_a_moved_pointer(const jit::Variant& v, const Launch& l) {
    for (const jit::Guard& g : v.traits.guards) {
      const bool value = g.kind == jit::Guard::SlotEquals || g.kind == jit::Guard::SlotInRange || (g.kind == jit::Guard::SlotAligned && kScratchPhase % g.value);
      if (!value) continue;
      const Slot& s = l.op->plan->info->slots[g.a];
      if (s.source != Slot::Param) continue;
      for (const auto& [at, t] : l.moved) if (at == s.offset) return true;
    }
    return false;
  }

  rt::Fault run_one_by_one(ExecEnv& env) const {
    g_fallbacks.add();
    for (const Launch& l : launches) if (const rt::Fault f = run_launch(*l.op, l.fp, env)) return f;
    return rt::kNoFault;
  }

  // Region function: plain data only, because guest code may unwind it.
  static void run_chunks(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Region& r = *static_cast<Region*>(ctx);
    const FusedAction& a = *r.action;
    WorkerCtx* w = &rt::worker_ctx(slot);
    const uintptr_t scratch = scratch_of(*w);
    Record* records = reinterpret_cast<Record*>(scratch + r.records);
    const size_t n = a.launches.size();
    for (size_t i = 0; i < n; i++) {
      const Launch& l = a.launches[i];
      records[i].launch = l.op->launch;
      if (l.moved.empty()) continue;
      std::memcpy(records[i].params, l.op->launch.params, l.op->plan->info->param_bytes);
      records[i].launch.params = records[i].params;
    }
    const uint64_t last = std::min(a.tiles.size(), end * r.tiles_per_chunk);
    for (uint64_t t = begin * r.tiles_per_chunk; t < last; t++) {
      const Box3 tile = a.tiles.box(t);
      for (size_t i = 0; i < n; i++) {
        const Launch& l = a.launches[i];
        GwBox box;
        if (!clip(tile, l.op->launch, &box)) continue;
        for (const auto& [at, index] : l.moved) {
          const Temporary& temp = a.temporaries[index];
          uintptr_t p;
          std::memcpy(&p, static_cast<const char*>(l.op->launch.params) + at, sizeof p);
          p += scratch + temp.offset - a.start_of(temp, tile);
          std::memcpy(records[i].params + at, &p, sizeof p);
        }
        run_box(*r.variants[i], records[i].launch, w, box);
      }
    }
  }

  // The address that the first byte of the temporary's scratch stands for in this tile, rounded down so that addresses keep their phase.
  uintptr_t start_of(const Temporary& t, const Box3& tile) const {
    uintptr_t lo = ~uintptr_t(0);
    for (const ConcreteAccess& x : t.accesses) if (const Range r = touched_by(x, tile); r.size()) lo = std::min(lo, r.lo);
    return lo & ~uintptr_t(kScratchPhase - 1);
  }
};

// ---- finding groups -------------------------------------------------------------------------------------------------------

class Builder {
 public:
  explicit Builder(PendingGraph& g) : g_(g) {}

  // Is the launch of a kind that can be cut into tiles at all?
  static bool suitable(const PendingGraph::Node& n) {
    if (n.op->kind != OpKind::Launch || n.state != PendingGraph::State::Pending || n.fence) return false;
    const KernelInfo& info = *n.op->launch.plan->info;
    return n.fp->known && n.fp->order_free && info.gid_only && info.free_iteration_space() && !info.host_visible_effects && info.param_bytes <= 256;
  }

  bool start(Id id) {
    members_.clear();
    patterns_.clear();
    outside_.clear();
    frees_.clear();
    dependence_ = {};
    return try_add(id);
  }

  // Adds the launch if tiles stay independent. False: nothing has changed.
  bool try_add(Id id) {
    const PendingGraph::Node& n = g_.node(id);
    if (members_.size() == kMaxGroup) return false;
    if (!members_.empty()) {
      if (n.op->launch.plan->mxcsr != members_[0].node->op->launch.plan->mxcsr) return false;
      for (Id k : outside_) if (tainted(k) && g_.reaches(k, id)) return false;  // a dependence would leave the group and come back
      for (const Range& w : n.fp->writes) if (touches_freed(w)) return false;
      for (const Range& r : n.fp->reads) if (touches_freed(r)) return false;
    }
    DistanceBox dependence = dependence_;
    bool shares = members_.empty();
    for (const ConcreteAccess& x : n.fp->accesses) {
      for (const Pattern& p : patterns_) {
        if (!x.hull.overlaps(p.access.hull)) continue;
        shares = true;
        if (x.mode == Mode::Read && !p.writes) continue;
        dependence.include(distance_between(p.access, x));
        if (dependence.status == DistanceBox::Unknown) return false;
      }
    }
    if (!shares && plain_ns(id) > kSmallLaunchNs) return false;  // big launches without common data gain nothing
    std::vector<Member> members = members_;
    members.push_back({id, &n});
    if (!can_cut(members, dependence)) return false;
    const size_t known = patterns_.size();
    for (const ConcreteAccess& x : n.fp->accesses) note(x);
    if (patterns_.size() > kMaxArrays && known) {
      patterns_.resize(known);
      return false;
    }
    members_ = std::move(members);
    dependence_ = dependence;
    return true;
  }

  // An operation that stays outside. Frees of arrays of the group join it, so that these arrays can turn out to be temporaries.
  void pass_by(Id id) {
    const PendingGraph::Node& n = g_.node(id);
    if (n.state == PendingGraph::State::Dead) return;
    if (n.op->kind == OpKind::Free && n.state == PendingGraph::State::Pending && n.fp->known && uses(n.fp->writes)) {
      for (Id k : outside_) if (tainted(k) && g_.reaches(k, id)) return outside_.push_back(id);  // somebody else still needs the array
      frees_.push_back(id);
      return;
    }
    outside_.push_back(id);
  }

  size_t size() const { return members_.size(); }
  const std::vector<Member>& members() const { return members_; }

  // Proposes the group to the graph.
  bool propose() {
    if (members_.size() < 2) return false;
    std::vector<Id> ids, launches;
    for (const Member& m : members_) launches.push_back(m.id);
    ids = launches;
    ids.insert(ids.end(), frees_.begin(), frees_.end());
    std::sort(ids.begin(), ids.end());

    const uint64_t signature = g_.signature(ids);
    double plain = 0;
    bool plain_known = true;
    for (const Member& m : members_) {
      const double ns = plain_ns(m.id);
      plain += ns;
      plain_known &= ns > 0;
    }
    auto recipe = std::const_pointer_cast<Recipe>(std::static_pointer_cast<const Recipe>(g_.recipe("fuse", signature)));
    if (!recipe) {
      recipe = std::make_shared<Recipe>();
      g_.store_recipe("fuse", signature, recipe);
    }
    recipe->set_plain(plain_known ? plain : 0);
    if (recipe->loses()) return false;

    auto a = std::make_unique<FusedAction>();
    a->recipe = recipe;
    a->tiles = tiles();
    a->same_thread_only = dependence_.zero();
    for (const Member& m : members_) {
      a->launches.push_back({&m.node->op->launch, m.node->fp, m.node->kernel, {}});
      a->threads += m.node->op->launch.launch.nblocks * m.node->op->launch.launch.threads_per_block;
    }
    find_temporaries(*a);
    a->est_ns = recipe->expected(plain_known ? plain * expected_gain(*a) : 0);
    return g_.replace(ids, std::move(a)) == GW_OK;
  }

 private:
  static constexpr double kSmallLaunchNs = 20000;

  double plain_ns(Id id) const { return plain_cost(*g_.node(id).op); }
  bool tainted(Id k) const {
    for (const Member& m : members_) if (m.id < k && g_.reaches(m.id, k)) return true;
    return false;
  }
  bool uses(const std::vector<Range>& ranges) const {
    for (const Range& r : ranges) for (const Pattern& p : patterns_) if (p.access.hull.overlaps(r)) return true;
    return false;
  }
  bool touches_freed(Range r) const {
    for (Id f : frees_) for (const Range& w : g_.node(f).fp->writes) if (w.overlaps(r)) return true;
    return false;
  }
  void note(const ConcreteAccess& x) {
    for (Pattern& p : patterns_) {
      if (!same_geometry(p.access, x) || !(p.access.guard == x.guard)) continue;
      p.reads |= x.mode != Mode::Write;
      p.writes |= x.mode != Mode::Read;
      return;
    }
    patterns_.push_back({x, x.mode != Mode::Write, x.mode != Mode::Read});
  }

  static uint32_t full_extent(const std::vector<Member>& members, int axis) {
    uint32_t n = 1;
    for (const Member& m : members) n = std::max(n, extent(*m.node, axis));
    return n;
  }
  static bool can_cut(const std::vector<Member>& members, const DistanceBox& d) {
    for (int k = 0; k < 3; k++) if (full_extent(members, k) > 1 && d.zero(k)) return true;
    return false;
  }

  Tiles tiles() const {
    uint32_t full[3];
    bool may_cut[3];
    for (int k = 0; k < 3; k++) {
      full[k] = full_extent(members_, k);
      may_cut[k] = dependence_.zero(k);
    }
    std::vector<ConcreteAccess> accesses;
    for (const Pattern& p : patterns_) accesses.push_back(p.access);
    return cut_tiles(full, may_cut, accesses);
  }

  // Arrays that need not reach memory.
  void find_temporaries(FusedAction& a) {
    std::vector<Range> seen;
    for (const Pattern& p : patterns_) {
      if (!p.writes) continue;
      const Range allocation = rt::arena_range(p.access.hull.lo);
      if (!allocation.size() || !allocation.contains(p.access.hull) || std::find(seen.begin(), seen.end(), allocation) != seen.end()) continue;
      seen.push_back(allocation);
      Temporary t;
      t.allocation = allocation;
      std::vector<std::pair<size_t, uint32_t>> moved;  // (launch, parameter offset)
      if (is_temporary(allocation, &t, &moved)) {
        t.span = widest_tile(a, t);
        if (t.span <= 4 * kTileBytes) {
          for (const auto& [launch, at] : moved) a.launches[launch].moved.push_back({at, uint32_t(a.temporaries.size())});
          a.temporaries.push_back(std::move(t));
        }
      }
    }
    // Arrays whose lives do not overlap share a place. Places are spaced unevenly, so that a load does not have to wait for a store 4 KB away.
    std::vector<int> free_from;                // per place: the launch from which on it is free
    std::vector<size_t> size;
    for (Temporary& t : a.temporaries) {
      size_t place = 0;
      while (place < free_from.size() && free_from[place] > t.first) place++;
      if (place == free_from.size()) {
        free_from.push_back(0);
        size.push_back(0);
      }
      free_from[place] = t.last + 1;
      size[place] = std::max(size[place], t.span);
      t.offset = place;                        // turned into bytes below
    }
    std::vector<size_t> start(size.size() + 1, 0);
    for (size_t p = 0; p < size.size(); p++) start[p + 1] = start[p] + (size[p] + kScratchPhase + 1024 + 4095) / 4096 * 4096 + 1024;
    for (Temporary& t : a.temporaries) t.offset = start[t.offset];
    a.scratch_bytes = (start.back() + 63) & ~size_t(63);
    g_privatised.add(a.temporaries.size());
  }

  bool is_temporary(Range allocation, Temporary* t, std::vector<std::pair<size_t, uint32_t>>* moved) const {
    if (host_may_watch(allocation)) return false;
    const Id first = members_.front().id, last = members_.back().id;
    std::vector<ConcreteAccess> written;       // by earlier launches of the group
    t->first = -1;
    for (size_t i = 0; i < members_.size(); i++) {
      const PendingGraph::Node& n = *members_[i].node;
      const jit::LaunchPlan& plan = *n.op->launch.plan;
      std::vector<ConcreteAccess> writes;
      for (const ConcreteAccess& x : n.fp->accesses) {
        if (!x.hull.overlaps(allocation)) continue;
        if (!x.gid_affine || !x.affine || x.slot < 0 || x.mode == Mode::Atomic) return false;
        if (!plan.summary->rebasable[size_t(x.slot)] || plan.info->slots[size_t(x.slot)].source != Slot::Param) return false;
        if (x.mode == Mode::Read) {
          const bool defined = std::any_of(written.begin(), written.end(), [&](const ConcreteAccess& w) { return same_geometry(w, x) && covers(w.guard, x.guard); });
          if (!defined) return false;
        } else {
          if (!injective(x, x.guard)) return false;
          if (x.exact) writes.push_back(x);
        }
        // With different strides the distance between two accesses, and so the space needed, would change from tile to tile.
        if (!t->accesses.empty() && !std::equal(x.tid_stride, x.tid_stride + 3, t->accesses[0].tid_stride)) return false;
        if (t->first < 0) t->first = int(i);
        t->last = int(i);
        t->accesses.push_back(x);
        const std::pair<size_t, uint32_t> m{i, plan.info->slots[size_t(x.slot)].offset};
        if (std::find(moved->begin(), moved->end(), m) == moved->end()) moved->push_back(m);
      }
      written.insert(written.end(), writes.begin(), writes.end());
    }
    // A pointer that moves must not be the root of anything outside this allocation, nor be used by a launch through a second parameter unnoticed.
    for (const auto& [i, at] : *moved) {
      for (const ConcreteAccess& x : members_[i].node->fp->accesses) {
        if (x.slot >= 0 && members_[i].node->op->launch.plan->info->slots[size_t(x.slot)].offset == at && !allocation.contains(x.hull)) return false;
      }
    }
    // Nobody else looks at it: neither operations that are passed by, nor anything after the group.
    for (Id k = first + 1; k < g_.size(); k++) {
      if (k > last) break;
      const PendingGraph::Node& n = g_.node(k);
      const bool member = std::any_of(members_.begin(), members_.end(), [&](const Member& m) { return m.id == k; });
      if (member || n.state == PendingGraph::State::Dead || n.op->kind == OpKind::Free) continue;
      if (!n.fp->known) return false;
      for (const Range& r : n.fp->reads) if (r.overlaps(allocation)) return false;
      for (const Range& r : n.fp->writes) if (r.overlaps(allocation)) return false;
    }
    Range all = t->accesses[0].hull;
    for (const ConcreteAccess& x : t->accesses) all = {std::min(all.lo, x.hull.lo), std::max(all.hi, x.hull.hi)};
    const bool freed_inside = touches_freed(all);
    return freed_inside || !g_.live_after(all, last);
  }

  // Most bytes of the temporary that one tile touches, counted from a rounded start. Tiles differ only where guards cut them, and those touch less.
  size_t widest_tile(const FusedAction& a, const Temporary& t) const {
    const Box3 tile = a.tiles.first();
    uintptr_t lo = ~uintptr_t(0), hi = 0;
    for (ConcreteAccess x : t.accesses) {
      x.guard = tile;
      const Range r = touched_by(x, tile);
      lo = std::min(lo, r.lo);
      hi = std::max(hi, r.hi);
    }
    return hi - lo + kScratchPhase;
  }

  // Expected time of the group relative to its launches one by one, from the bytes that travel between L2 and memory. Rough; measurements replace it.
  double expected_gain(const FusedAction& a) const {
    double apart = 0, together = 0;
    for (const Member& m : members_) for (const ConcreteAccess& x : m.node->fp->accesses) apart += double(x.hull.size());
    for (const Pattern& p : patterns_) {
      const bool temporary = std::any_of(a.temporaries.begin(), a.temporaries.end(), [&](const Temporary& t) { return t.allocation.overlaps(p.access.hull); });
      if (!temporary) together += double(p.access.hull.size());
    }
    const double cache = double(cpu().l2) * rt::num_slots();
    if (apart <= cache) return 0.95;           // saves forks and joins only
    return std::clamp(together / apart, 0.1, 0.95);
  }

  PendingGraph& g_;
  std::vector<Member> members_;
  std::vector<Pattern> patterns_;
  std::vector<Id> outside_, frees_;
  DistanceBox dependence_;
};

class Fuse final : public Pass {
 public:
  const char* name() const override { return "fuse"; }
  int order() const override { return kOrderFuse; }
  uint32_t min_launches() const override { return 2; }
  void forget_kernel(const jit::Kernel*) override { JointLaunch::wait_for_builds(); }

  bool run(PendingGraph& g) override {
    bool changed = false;
    std::vector<uint8_t> tried(g.size(), 0);
    Builder b(g);
    for (Id i = 0; i < g.size(); i++) {
      if (tried[i] || !Builder::suitable(g.node(i))) continue;
      if (!b.start(i)) continue;       // a single thread, for example
      const Id end = std::min(g.size(), i + kLookahead);
      for (Id j = i + 1; j < end && !g.node(j).fence; j++) {
        if (tried[j] || !Builder::suitable(g.node(j)) || !b.try_add(j)) b.pass_by(j);
      }
      if (!b.propose()) continue;
      changed = true;
      for (const Member& m : b.members()) tried[m.id] = 1;
    }
    return changed;
  }
};

}  // namespace

std::unique_ptr<Pass> make_fuse_pass() { return std::make_unique<Fuse>(); }

}  // namespace gw::planner
