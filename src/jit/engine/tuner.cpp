// tuner.cpp - which variant runs. See Tuner in engine.h and Race in impl.h.
//
// Life of a class. Its first launch gets the code that is ready soonest. Better code arrives from the compile threads and races against it: chunks of live launches
// go to the racing variants at random, and the one with the least time per thread stays, as soon as chance cannot explain the difference. When the class has used
// enough time, more alternatives are compiled. Meanwhile observe() watches what stays the same from launch to launch and asks for a variant that relies on it; such a special variant is tried
// against the best general one before it is used for good. When nothing is left to learn the class is settled, and choose() is one load.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "base/env.h"
#include "jit/engine/impl.h"

namespace gw::jit {

namespace {

constexpr uint32_t kMinChunks = 8;           // per arm, before a decision
constexpr uint64_t kMinNs = 200'000;
constexpr uint32_t kHopelessChunks = 6;      // an arm this much slower leaves early
constexpr double kHopeless = 1.5;
constexpr double kSigmas = 3;                // a difference counts if it is this much larger than what the spread of the chunks can explain
constexpr double kSame = 0.05;               // variants that are certainly this close need no more measurements
constexpr uint32_t kDecisiveChunks = 64;     // per arm: decide anyway
constexpr uint32_t kSameLaunches = 8;        // equal in so many launches in a row, or
constexpr uint64_t kSameNs = 20'000'000;     // in two launches after so much run time: worth a special variant
constexpr uint32_t kPatience = 64;           // launches after which observation without result ends
constexpr uint32_t kMaxSpecials = 4, kMaxRequests = 16;
constexpr uint64_t kAlternativesNs = 5'000'000;
constexpr double kAlternativeCost = 2.5;     // relative to the best proposal
constexpr double kGain = 0.98;               // a special variant must be this much faster to be worth its checks

bool tuning_allowed() { return config().tune && config().variant < 0; }

void add(Arm& a, uint64_t threads, uint64_t ns) {
  a.threads.fetch_add(threads, std::memory_order_relaxed);
  a.ns.fetch_add(ns, std::memory_order_relaxed);
  const double rate = double(ns) / double(threads);
  a.sum.fetch_add(rate, std::memory_order_relaxed);
  a.squares.fetch_add(rate * rate, std::memory_order_relaxed);
  a.chunks.fetch_add(1, std::memory_order_relaxed);
}
bool measured(const Arm& a) { return a.chunks.load(std::memory_order_relaxed) >= kMinChunks && a.ns.load(std::memory_order_relaxed) >= kMinNs; }

// Chunks of one launch can differ far more than variants do: in a picture of the Mandelbrot set one row takes a hundred times as long as another. So a mean over a
// few chunks says nothing by itself. This is the uncertainty of the difference between two of them.
double doubt(const Arm& a, const Arm& b) {
  auto variance_of_mean = [](const Arm& x) {
    const double n = x.chunks.load(std::memory_order_relaxed);
    if (n < 2) return double(INFINITY);
    const double mean = x.sum.load(std::memory_order_relaxed) / n;
    return std::max(0.0, x.squares.load(std::memory_order_relaxed) / n - mean * mean) / (n - 1);
  };
  return kSigmas * std::sqrt(variance_of_mean(a) + variance_of_mean(b));
}
// Do the measurements tell which of the two is faster, or that it does not matter?
bool comparable(const Arm& a, const Arm& b) {
  if (!measured(a) || !measured(b)) return false;
  if (std::min(a.chunks.load(std::memory_order_relaxed), b.chunks.load(std::memory_order_relaxed)) >= kDecisiveChunks) return true;
  const double difference = std::abs(a.rate() - b.rate()), d = doubt(a, b);
  return difference > d || difference + d <= kSame * std::min(a.rate(), b.rate());
}

uint32_t arms_left(const Race& r) {
  uint32_t left = 0;
  for (uint32_t i = 0; i < r.n.load(std::memory_order_acquire); i++) left += !r.arms[i].out.load(std::memory_order_relaxed);
  return left;
}

// Identifies launches of equal cost when the summary cannot compute it. Never 0.
uint64_t cost_key(const LaunchPlan& p, const GwLaunch& launch) {
  uint64_t h = hash_combine(launch.grid[0], uint64_t(launch.grid[1]) << 32 | launch.grid[2]);
  for (uint16_t s : p.summary->trip_slots) h = hash_combine(h, load_slot(p.info->slots[s], launch.params, p.globals));
  return h | 1;
}

double units_of(const LaunchPlan& p, const GwLaunch& launch) {
  if (!p.footprint) return NAN;
  uint64_t slots[256];
  if (p.info->slots.size() > 256) return NAN;
  load_slots(*p.info, launch.params, p.globals, slots);
  return analysis::launch_cost(*p.footprint, {slots, p.globals, {launch.grid[0], launch.grid[1], launch.grid[2]}});
}

// --- records of earlier processes

CacheKey winner_key(const Kernel::Impl& k, const ClassState& c) {
  return CacheKey{}.mix(toolchain_hash()).mix(k.data->content_hash).mix(c.key).mix(uint64_t(isa())).mix(0x3177);
}
void write_spec(Writer& w, const CompileSpec& s) {
  w.pod(s.backend); w.pod(s.isa); w.pod(s.fp16); w.pod(s.bf16); w.pod(s.entries); w.pod(s.contract);
  w.pod(s.tile.lanes); w.pod(s.tile.parts); w.pod(s.tile.rows); w.pod(s.tile.axis); w.pod(s.tile.row_axis); w.pod(s.tile.whole_block);
  w.pod(s.block); w.pod(s.grid);
  w.pod(uint64_t(s.guards.size()));
  for (const Guard& g : s.guards) { w.pod(g.kind); w.pod(g.a); w.pod(g.b); w.pod(g.value); w.pod(g.value2); }
  w.pod(s.inline_budget); w.pod(s.nt); w.pod(s.prefetch_bytes); w.pod(s.strip); w.pod(s.loop_mode); w.pod(s.effort);
}
CompileSpec read_spec(Reader& r) {
  CompileSpec s;
  auto get = [&](auto& v) { v = r.pod<std::remove_reference_t<decltype(v)>>(); };
  get(s.backend); get(s.isa); get(s.fp16); get(s.bf16); get(s.entries); get(s.contract);
  get(s.tile.lanes); get(s.tile.parts); get(s.tile.rows); get(s.tile.axis); get(s.tile.row_axis); get(s.tile.whole_block);
  get(s.block); get(s.grid);
  s.guards.resize(r.count(21));
  for (Guard& g : s.guards) { get(g.kind); get(g.a); get(g.b); get(g.value); get(g.value2); }
  get(s.inline_budget); get(s.nt); get(s.prefetch_bytes); get(s.strip); get(s.loop_mode); get(s.effort);
  return s;
}

// Race::m is held.
void save_winner(ClassState& c) {
  Race& r = c.race_state;
  const Variant* best = c.best.load(std::memory_order_acquire);
  if (!r.dirty || !engine().disk.enabled() || !best) return;
  r.dirty = false;
  Writer w;
  w.pod(c.ps_per_unit.load(std::memory_order_relaxed));
  write_spec(w, best->spec);
  const SpecialList* specials = c.special.load(std::memory_order_acquire);
  const Race::Trial* trial = r.trial.load(std::memory_order_acquire);
  std::vector<const Variant*> proven;
  if (specials) for (const Variant* v : specials->v) if (!trial || trial->special.variant != v) proven.push_back(v);
  w.pod(uint64_t(proven.size()));
  for (const Variant* v : proven) write_spec(w, v->spec);
  engine().disk.store(winner_key(Kernel::Impl::of(*c.kernel), c), w.take());
}

// --- special variants

void publish_specials(ClassState& c, std::vector<const Variant*> v) {
  auto list = std::make_unique<SpecialList>(SpecialList{std::move(v)});
  c.special.store(list->v.empty() ? nullptr : list.get(), std::memory_order_release);
  c.lists.push_back(std::move(list));
}

void update_settled(ClassState& c);

void start_trial(ClassState& c, const Variant* special, const Variant* rival) {
  Race& r = c.race_state;
  auto trial = std::make_unique<Race::Trial>();
  trial->special.variant = special;
  trial->rival.variant = rival;
  r.trial.store(trial.get(), std::memory_order_release);
  r.trials.push_back(std::move(trial));
  r.unsettled = 0;  // it gets its time before a decision is forced
}

enum class Origin { Fresh, Successor /* of the special variant in use, made from a better general one */, Record /* it won in an earlier process */ };
void special_arrived(ClassState& c, const Variant* v, Origin origin) {
  Race& r = c.race_state;
  r.pending.store(false, std::memory_order_release);
  if (!v) return;
  if (is_general(*v)) return variant_arrived(c, v, 0);  // it did not need any of the facts
  std::lock_guard lock(r.m);
  std::vector<const Variant*> all;
  if (const SpecialList* old = c.special.load(std::memory_order_relaxed)) all = old->v;
  if (std::find(all.begin(), all.end(), v) != all.end()) return;
  if (origin != Origin::Record) {
    start_trial(c, v, origin == Origin::Successor && !all.empty() ? all.front() : c.best.load(std::memory_order_acquire));
    c.tuning.store(1, std::memory_order_release);
  }
  all.insert(all.begin(), v);
  if (all.size() > kMaxSpecials) all.pop_back();
  publish_specials(c, std::move(all));
}

void request_special(ClassState& c, const CompileSpec& spec, Origin origin) {
  Kernel::Impl& k = Kernel::Impl::of(*c.kernel);
  c.race_state.pending.store(true, std::memory_order_release);
  k.build_later(spec, Urgency::Background, [&c, origin](const Variant* v) { special_arrived(c, v, origin); });
}

// Pairs of pointer slots whose accesses matter to each other: at least one of the two is written through.
std::vector<std::pair<uint16_t, uint16_t>> alias_pairs(const LaunchPlan& p) {
  const size_t n = p.info->slots.size();
  std::vector<uint8_t> used(n), written(n);
  for (const analysis::Access& a : p.summary->footprint.accesses) {
    if (a.slot < 0 || size_t(a.slot) >= n) continue;
    used[a.slot] = 1;
    if (a.mode != analysis::Mode::Read) written[a.slot] = 1;
  }
  std::vector<std::pair<uint16_t, uint16_t>> pairs;
  for (uint16_t a = 0; a < n; a++) {
    for (uint16_t b = a + 1; b < n; b++) if (used[a] && used[b] && (written[a] || written[b]) && pairs.size() < 64) pairs.push_back({a, b});
  }
  return pairs;
}

// Looks at a launch that ran, or will run, without a special variant. Returns the spec of one that is worth compiling now.
std::optional<CompileSpec> observe(ClassState& c, const LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint* fp) {
  Race& r = c.race_state;
  std::unique_lock lock(r.m, std::try_to_lock);
  if (!lock) return std::nullopt;  // not important enough to wait
  const std::vector<Slot>& slots = p.info->slots;
  if (!r.observed++) {
    r.last_slots.assign(slots.size(), 0);
    r.same_for.assign(slots.size(), 0);
    r.pairs = alias_pairs(p);
    r.disjoint = ~0ull;
    r.order_free = true;
  }
  for (size_t i = 0; i < slots.size(); i++) {
    const uint64_t v = load_slot(slots[i], launch.params, p.globals);
    r.same_for[i] = r.same_for[i] && v == r.last_slots[i] ? r.same_for[i] + 1 : 1;
    r.last_slots[i] = v;
  }
  const Dim3 grid{launch.grid[0], launch.grid[1], launch.grid[2]};
  r.same_grid = r.same_grid && grid == r.last_grid ? r.same_grid + 1 : 1;
  r.last_grid = grid;
  if (fp && fp->known) {
    r.with_footprint++;
    r.order_free &= fp->order_free;
    for (size_t i = 0; i < r.pairs.size(); i++) if (!hulls_disjoint(*fp, r.pairs[i].first, r.pairs[i].second)) r.disjoint &= ~(1ull << i);
  } else {
    r.with_footprint = 0;
  }
  r.launches_since_change++;

  const bool long_enough = r.run_ns.load(std::memory_order_relaxed) >= kSameNs;
  const uint32_t needed = long_enough ? 2 : kSameLaunches;
  if (r.launches_since_change < needed || r.requested >= kMaxRequests || r.pending.load(std::memory_order_acquire)) return std::nullopt;
  const Variant* best = c.best.load(std::memory_order_acquire);
  if (!best || best->spec.backend == BackendId::Interp) return std::nullopt;

  CompileSpec spec = best->spec;
  spec.entries &= ~uint32_t(kInline);  // that one belongs to the general variant: a special one would decline too often
  spec.inline_budget = 0;
  spec.effort = std::max<uint8_t>(spec.effort, 2);
  spec.block = p.block;
  if (r.same_grid >= needed) spec.grid = grid;
  for (size_t i = 0; i < slots.size(); i++) {
    if (slots[i].kind == ParamKind::Pointer) {
      if (r.last_slots[i] % 64 == 0) spec.guards.push_back({Guard::SlotAligned, uint16_t(i), 0, 64});
    } else if (slots[i].kind != ParamKind::Float && r.same_for[i] >= needed) {
      // Floating-point constants stay out: folding x * 1 or x + 0 would lose the flush of denormals and quiet no signalling NaN.
      spec.guards.push_back({Guard::SlotEquals, uint16_t(i), 0, r.last_slots[i]});
    }
  }
  if (r.with_footprint >= needed) {
    for (size_t i = 0; i < r.pairs.size(); i++) if (r.disjoint >> i & 1) spec.guards.push_back({Guard::NoAlias, r.pairs[i].first, r.pairs[i].second});
    if (r.order_free) spec.guards.push_back({Guard::OrderFree});
  }
  r.launches_since_change = 0;
  r.requested++;
  r.respecialise.store(false, std::memory_order_relaxed);
  r.disjoint = ~0ull;  // the next special variant gets a fresh look
  r.order_free = true;
  if (spec.guards.empty() && !spec.grid.x) return std::nullopt;
  return spec;
}

// --- decisions. Race::m is held.

void decide_trial(ClassState& c, bool enough) {
  Race& r = c.race_state;
  Race::Trial* t = r.trial.load(std::memory_order_acquire);
  if (!t || !(enough || comparable(t->special, t->rival))) return;
  const Arm &special = t->special, &rival = t->rival;
  const bool keep = !rival.threads || !special.threads || special.rate() <= kGain * rival.rate();
  log(2, "%s: special variant %u %s: %.3f against %.3f ns per thread", c.kernel->name().c_str(), special.variant->id, keep ? "stays" : "goes", special.rate(), rival.rate());
  r.trial.store(nullptr, std::memory_order_release);
  r.dirty = true;
  if (keep) return;
  std::vector<const Variant*> rest;
  if (const SpecialList* s = c.special.load(std::memory_order_relaxed)) rest = s->v;
  std::erase(rest, special.variant);
  // Is the next one, which may be made from older code, worth more?
  if (!rest.empty()) start_trial(c, rest.front(), c.best.load(std::memory_order_acquire));
  publish_specials(c, std::move(rest));
}

void decide_race(ClassState& c, bool enough) {
  Race& r = c.race_state;
  const uint32_t n = r.n.load(std::memory_order_acquire);
  if (arms_left(r) < 2) return;
  Arm* leader = nullptr;
  for (uint32_t i = 0; i < n; i++) {
    Arm& a = r.arms[i];
    if (!a.out.load(std::memory_order_relaxed) && a.chunks >= kHopelessChunks && (!leader || a.rate() < leader->rate())) leader = &a;
  }
  // An arm without measurements after so many launches is most likely too fast to be measured. It must not lose for that, least of all against the interpreter,
  // whose chunks are always long enough. So believe the proposals, unless everybody has been measured.
  bool all_measured = leader != nullptr;
  for (uint32_t i = 0; i < n; i++) all_measured &= r.arms[i].out || r.arms[i].chunks >= kHopelessChunks;
  if (!all_measured && enough) {
    leader = nullptr;
    for (uint32_t i = 0; i < n; i++) if (!r.arms[i].out && (!leader || r.arms[i].expected_ns < leader->expected_ns)) leader = &r.arms[i];
  }
  if (!leader) return;
  for (uint32_t i = 0; i < n; i++) {
    Arm& a = r.arms[i];
    if (&a == leader || a.out) continue;
    const bool hopeless = a.chunks >= kHopelessChunks && a.rate() > kHopeless * leader->rate() && a.rate() - leader->rate() > doubt(a, *leader);
    if (enough || hopeless || comparable(a, *leader)) a.out = true;
  }
  if (arms_left(r) > 1) return;
  log(2, "%s: %s variant %u wins with %.3f ns per thread: %s", c.kernel->name().c_str(), backend_name(leader->variant->spec.backend), leader->variant->id, leader->rate(),
      leader->variant->traits.notes.c_str());
  r.dirty = true;
  if (c.best.load(std::memory_order_acquire) == leader->variant) return;
  Kernel::Impl::of(*c.kernel).publish_best(c, leader->variant);
  // Special variants made from other code beat that, but do they beat this? And this one may have special versions, too.
  if (const SpecialList* s = c.special.load(std::memory_order_relaxed)) {
    start_trial(c, s->v.front(), leader->variant);
    r.respecialise.store(true, std::memory_order_relaxed);
  }
}

// More variants to race, once the class has shown that it matters.
std::vector<Proposal> next_alternatives(ClassState& c) {
  Race& r = c.race_state;
  if (r.alternatives_requested || r.run_ns.load(std::memory_order_relaxed) < kAlternativesNs || arms_left(r) > 1) return {};
  r.alternatives_requested = true;
  std::vector<Proposal> next;
  for (size_t i = 1; i < c.proposals.size() && next.size() < 3; i++) {
    if (c.proposals[i].cost <= kAlternativeCost * c.proposals[0].cost) next.push_back(c.proposals[i]);
  }
  return next;
}

void update_settled(ClassState& c) {
  Race& r = c.race_state;
  const bool busy = arms_left(r) > 1 || r.trial.load(std::memory_order_acquire) || r.pending.load(std::memory_order_acquire) || r.respecialise.load(std::memory_order_relaxed);
  if (busy) return c.tuning.store(1, std::memory_order_release);
  // If a special variant of an earlier process serves all launches, nothing is ever observed or requested. Then the class has settled once its alternatives have
  // been raced. Not before: they may be better for the launches of this process, and report() asks for them only while the class has not settled.
  const bool raced = r.alternatives_requested || c.proposals.size() < 2;
  if (r.observed >= kPatience || r.requested || (r.served >= kSameLaunches && raced)) {
    c.tuning.store(2, std::memory_order_release);
    save_winner(c);
  } else {
    c.tuning.store(0, std::memory_order_release);  // no race is open: 1 would keep launches out of batches
  }
}

}  // namespace

bool hulls_disjoint(const analysis::ConcreteFootprint& fp, int32_t a, int32_t b) {
  for (const analysis::ConcreteAccess& x : fp.accesses) {
    if (x.slot != a) continue;
    for (const analysis::ConcreteAccess& y : fp.accesses) {
      if (y.slot != b || (x.mode == analysis::Mode::Read && y.mode == analysis::Mode::Read)) continue;
      if (x.hull.overlaps(y.hull)) return false;
    }
  }
  return true;
}

void variant_arrived(ClassState& c, const Variant* v, double expected_ns) {
  Race& r = c.race_state;
  std::lock_guard lock(r.m);
  const uint32_t n = r.n.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < n; i++) if (r.arms[i].variant == v) return;
  if (!tuning_allowed()) {
    // The proposals decide.
    const Variant* best = c.best.load(std::memory_order_acquire);
    if (best != v && (!n || expected_ns < r.arms[0].expected_ns)) Kernel::Impl::of(*c.kernel).publish_best(c, v);
    if (!n || expected_ns < r.arms[0].expected_ns) {
      r.arms[0].variant = v;
      r.arms[0].expected_ns = expected_ns;
      r.n.store(1, std::memory_order_release);
    }
    c.tuning.store(2, std::memory_order_release);
    return;
  }
  if (n == Choice::kMax) return;
  for (uint32_t i = 0; i < n; i++) {
    if (!r.arms[i].out.load(std::memory_order_relaxed)) r.arms[i].clear();  // a new race for whoever is left
  }
  r.arms[n].variant = v;
  r.arms[n].expected_ns = expected_ns;
  r.launches_since_change = std::min(r.launches_since_change, kSameLaunches - 1);
  r.n.store(n + 1, std::memory_order_release);
  if (n) c.tuning.store(1, std::memory_order_release);
}

void recall_winner(Kernel::Impl& k, ClassState& c, std::vector<Proposal>* proposals) {
  if (!tuning_allowed() || !config().backend.empty()) return;
  const auto text = engine().disk.load(winner_key(k, c));
  if (!text) return;
  Reader r(*text);
  const float ps = r.pod<float>();
  const CompileSpec best = read_spec(r);
  std::vector<CompileSpec> specials(r.count(40));
  for (CompileSpec& s : specials) s = read_spec(r);
  if (!r.done() || size_t(best.backend) >= engine().backends.size() || !is_general(best)) return;
  if (ps > 0) c.ps_per_unit.store(ps, std::memory_order_relaxed);
  std::erase_if(*proposals, [&](const Proposal& p) { return p.spec.key() == best.key(); });
  const double cost = proposals->empty() ? 1 : 0.9 * proposals->front().cost, compile_us = proposals->empty() ? 1000 : proposals->front().compile_us;
  proposals->insert(proposals->begin(), {best, cost, compile_us});
  // The last to arrive is tried first: keep the order in which they were in use.
  for (size_t i = specials.size(); i--;) k.build_later(specials[i], Urgency::Background, [&c](const Variant* v) { special_arrived(c, v, Origin::Record); });
}

void save_winners(Kernel::Impl& k) {
  for (ClassState* c = k.all_classes.load(std::memory_order_acquire); c; c = c->next) {
    std::lock_guard lock(c->race_state.m);
    save_winner(*c);
  }
}

Tuner& Tuner::get() {
  static Tuner t;
  return t;
}

Expected<Choice> Tuner::choose(LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint* fp, uint32_t entries) {
  auto has_entries = [&](const Variant* v) { return (v->entries() & entries) == entries; };
  PlanClass& cls = *p.cls;
  const Variant* best = cls.best.load(std::memory_order_acquire);
  const SpecialList* specials = cls.special.load(std::memory_order_acquire);
  Choice choice;
  choice.n = 1;
  ClassState* c = state_of(p);
  const bool settled = cls.tuning.load(std::memory_order_acquire) == 2;
  if (best && has_entries(best) && !specials && (!c || (settled && c->cost_known))) {
    choice.v[0] = best;
    return choice;
  }
  if (!best || !has_entries(best)) {
    if (!c) return unsupported("this plan has no code and no kernel to compile");
    Expected<const Variant*> v = p.kernel->ensure(p, launch, entries);
    if (!v.ok()) return v.error();
    best = *v;
    specials = cls.special.load(std::memory_order_acquire);  // an earlier process may have left some
  }
  choice.v[0] = best;
  if (!c) return choice;
  Race& r = c->race_state;
  if (!c->cost_known) r.current.store(cost_key(p, launch), std::memory_order_relaxed);
  else if (!settled) r.units_per_thread.store(float(units_of(p, launch) / (double(launch.nblocks) * launch.threads_per_block)), std::memory_order_relaxed);

  choice.n = 0;
  auto offer = [&](const Variant* v) {
    if (!has_entries(v) || choice.n == Choice::kMax || std::find(choice.v, choice.v + choice.n, v) != choice.v + choice.n) return;
    choice.v[choice.n++] = v;
  };
  if (specials) {
    const auto at = std::find_if(specials->v.begin(), specials->v.end(), [&](const Variant* v) { return has_entries(v) && admissible(*v, p, launch, fp); });
    if (at != specials->v.end()) {
      offer(*at);
      const Race::Trial* t = r.trial.load(std::memory_order_acquire);
      if (t && t->special.variant == *at && admissible(*t->rival.variant, p, launch, fp)) offer(t->rival.variant);
    }
  }
  const bool special = choice.n > 0;
  if (!special) offer(best);
  if (settled || !tuning_allowed()) {
    // Settled means that nothing is racing. But if special variants were worth it, so may be others for launches that they do not cover.
    if (special || !specials || !tuning_allowed()) return choice;
  } else if (arms_left(r) > 1) {
    for (uint32_t i = 0, n = r.n.load(std::memory_order_acquire); i < n; i++) if (!r.arms[i].out.load(std::memory_order_relaxed)) offer(r.arms[i].variant);
  }
  const bool successor = r.respecialise.load(std::memory_order_relaxed);
  if (!special || successor) {
    if (auto spec = observe(*c, p, launch, fp)) request_special(*c, *spec, successor ? Origin::Successor : Origin::Fresh);
  }
  // Launches that are too short to be measured, or have nothing special about them, must come to an end as well.
  if (std::unique_lock lock(r.m, std::try_to_lock); lock && !settled) {
    r.served += special;
    if (++r.unsettled >= 4 * kPatience) {
      r.unsettled = 0;
      r.respecialise.store(false, std::memory_order_relaxed);  // no successor came. The race may ask for another one
      decide_trial(*c, true);
      decide_race(*c, true);
    }
    update_settled(*c);
  }
  return choice;
}

const Variant* Tuner::pick_racing(const Choice& c, LaunchPlan& p, uint32_t slot) {
  ClassState* state = state_of(p);
  if (!state) return c.v[0];
  // Not strictly in turn: a slot often gets the same chunks in every launch, and then each variant would, too. No number of launches could tell slow code from
  // chunks with much work.
  const uint32_t turn = state->race_state.turn[slot % 64].fetch_add(1, std::memory_order_relaxed);
  return c.v[hash_combine(turn, slot) % c.n];
}

void Tuner::report(LaunchPlan& p, const Variant* v, uint64_t threads, uint64_t ns) {
  ClassState* c = state_of(p);
  if (!c || !threads || !ns) return;
  Race& r = c->race_state;
  r.run_ns.fetch_add(ns, std::memory_order_relaxed);
  if (c->cost_known) {
    if (const float units = r.units_per_thread.load(std::memory_order_relaxed); units > 0) {
      const float now = float(double(ns) * 1000 / (double(threads) * units)), old = c->ps_per_unit.load(std::memory_order_relaxed);
      c->ps_per_unit.store(old > 0 ? old + 0.2f * (now - old) : now, std::memory_order_relaxed);
    }
  } else if (const uint64_t key = r.current.load(std::memory_order_relaxed)) {
    Race::Known& known = r.known[key >> 8 & 255];
    const float now = float(double(ns) / double(threads));
    const bool same = known.key.load(std::memory_order_relaxed) == key;
    const float old = known.ns_per_thread.load(std::memory_order_relaxed);
    known.ns_per_thread.store(same ? old + 0.2f * (now - old) : now, std::memory_order_relaxed);
    if (!same) known.key.store(key, std::memory_order_relaxed);
  }
  if (c->tuning.load(std::memory_order_acquire) == 2 || !tuning_allowed()) return;

  Race::Trial* t = r.trial.load(std::memory_order_acquire);
  if (t && t->special.variant == v) add(t->special, threads, ns);
  else if (t && t->rival.variant == v) add(t->rival, threads, ns);
  for (uint32_t i = 0, n = r.n.load(std::memory_order_acquire); i < n; i++) if (r.arms[i].variant == v) add(r.arms[i], threads, ns);

  std::vector<Proposal> more;
  {
    std::unique_lock lock(r.m, std::try_to_lock);
    if (!lock) return;
    decide_trial(*c, false);
    decide_race(*c, false);
    more = next_alternatives(*c);
    if (more.empty()) update_settled(*c);
  }
  Kernel::Impl& k = Kernel::Impl::of(*c->kernel);
  for (const Proposal& q : more) {
    k.build_later(q.spec, Urgency::Speculative, [c, cost = q.cost](const Variant* other) {
      if (other && is_general(*other)) variant_arrived(*c, other, cost);
    });
  }
}

void Tuner::flush() {
  // Every decision is written when it is made; what is left are learned costs, which kernels write when they are unloaded.
  engine().joint.for_each([](Kernel& k) { save_winners(Kernel::Impl::of(k)); });
}

Estimate estimate(const LaunchPlan& p, const GwLaunch& launch) {
  constexpr double kGuessPs = 100;  // one core, per instruction and thread: 4 lanes busy at 2.5 instructions per ns. On purpose too slow for good code
  const double threads = double(launch.nblocks) * launch.threads_per_block;
  const double units = units_of(p, launch);
  if (std::isfinite(units)) {
    const float ps = p.cls->ps_per_unit.load(std::memory_order_relaxed);
    return {units * (ps > 0 ? ps : kGuessPs) * 1e-3, true};
  }
  if (const ClassState* c = state_of(p)) {
    const uint64_t key = cost_key(p, launch);
    const Race::Known& known = c->race_state.known[key >> 8 & 255];
    if (known.key.load(std::memory_order_relaxed) == key) return {double(known.ns_per_thread.load(std::memory_order_relaxed)) * threads, true};
  }
  return {std::max(1u, p.summary ? p.summary->instructions : 1u) * threads * kGuessPs * 1e-3, false};
}

}  // namespace gw::jit
