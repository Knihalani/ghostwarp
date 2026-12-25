// The ledger: versions, facts, shadows and watches of device memory.
//
// Versions are stamps from one counter that also numbers allocations. The version of a block is the largest of
//   - the id of its allocation, for memory that was never written since it was allocated,
//   - the stamp of the last write to the block, or to all of the allocation,
//   - the stamp of the last note_unknown().
// A stamp is never used twice, so equal versions at two times mean that nothing happened in between, even if the memory was freed and allocated again.
//
// Registered memory (module variables in host storage) has versions and facts, but no shadows and no watches: it can disappear without passing through here first.
#include "runtime/ledger.h"

#include <algorithm>
#include <atomic>
#include <list>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "base/env.h"
#include "base/status.h"
#include "runtime/arena.h"
#include "runtime/arena_internal.h"
#include "runtime/ledger_internal.h"

namespace gw::rt {
namespace {

constexpr size_t kBlock = 64u << 10;

struct Fact {
  Ledger::FactKey key;
  std::shared_ptr<const void> value;
  size_t bytes;
  uint64_t alloc;                                    // id of the allocation
};
struct Watched { Range range; std::shared_ptr<Ledger::Watch> watch; };

// Everything known about one allocation. Exists from the first write, fact, shadow or watch until the allocation is freed.
struct Entry {
  Range range;
  uint64_t whole = 0;                                // last write that covered everything
  std::vector<uint64_t> blocks;                      // last write per block; empty while there has been none that covered only a part
  std::vector<Range> host_writes;                    // where the host may be writing: begin_host_write
  std::vector<std::list<Fact>::iterator> facts;
  std::vector<std::shared_ptr<Ledger::Shadow>> shadows;
  std::vector<Watched> watches;

  bool host_may_write(Range r) const {
    return std::any_of(host_writes.begin(), host_writes.end(), [&](Range h) { return h.overlaps(r); });
  }
  void set_version(Range r, uint64_t v) {
    if (r == range) {
      whole = v;
      return;
    }
    if (blocks.empty()) blocks.resize((range.size() + kBlock - 1) / kBlock, 0);
    std::fill(blocks.begin() + ptrdiff_t((r.lo - range.lo) / kBlock), blocks.begin() + ptrdiff_t((r.hi - 1 - range.lo) / kBlock) + 1, v);
  }
  uint64_t version(Range r) const {
    uint64_t v = whole;
    if (!blocks.empty()) for (size_t i = (r.lo - range.lo) / kBlock; i <= (r.hi - 1 - range.lo) / kBlock; i++) v = std::max(v, blocks[i]);
    return v;
  }
  // The host's permission ends, for each range as a whole, with the first operation that touches a part of it. It may have written until now.
  void end_host_writes(Range r) {
    std::erase_if(host_writes, [&](Range h) {
      if (!h.overlaps(r)) return false;
      set_version(h, new_stamp());
      return true;
    });
  }
};

struct State {
  // Protects all of this. Held for a few instructions; never while code of a fact, shadow or watch runs.
  mutable std::mutex mu;
  std::unordered_map<uint64_t, Entry> entries;       // by allocation id
  mutable std::list<Fact> facts;                     // most recently used first
  size_t fact_bytes = 0;
  std::atomic<uint64_t> everything{0};               // stamp of the last note_unknown
  std::atomic<uint64_t> knowledge{0};                // facts + shadows + watches
  std::atomic<uint64_t> host_writes{0};              // begin_host_write was called; never reset, so programs that do not use it save a lookup per operation
  std::atomic<uint64_t> writes{0}, hits{0}, misses{0}, materialised{0};

  Entry& entry_of(const AllocInfo& a) {
    Entry& e = entries[a.id];
    e.range = a.range;
    return e;
  }
  Entry* find(uint64_t id) {
    const auto it = entries.find(id);
    return it == entries.end() ? nullptr : &it->second;
  }
};
State& state() { static State* s = new State; return *s; }

size_t fact_budget() {
  static const size_t bytes = std::clamp<size_t>(arena_stats().limit / 16, 16u << 20, 1u << 30);
  return bytes;
}

// The one allocation that contains r, if there is one.
bool find_known(Range r, AllocInfo* a) { return r.lo < r.hi && arena_find(r.lo, a) && a->range.contains(r); }
Range intersect(Range a, Range b) { return {std::max(a.lo, b.lo), std::min(a.hi, b.hi)}; }

// Calls fn(allocation, part of r inside it) for everything that r touches. A range may reach over several allocations if a footprint was computed from a pointer
// into none of them. False: r is so large that looking at all of it makes no sense.
template <class Fn> bool for_each_part(Range r, const Fn& fn) {
  while (r.lo < r.hi) {
    AllocInfo a;
    if (!arena_find(r.lo, &a)) {
      if (r.size() > (1u << 20)) return false;
      r.lo += std::min<uintptr_t>(r.size(), 256 - r.lo % 256);  // allocations of the arena start at multiples of 256
      continue;
    }
    fn(a, intersect(r, a.range));
    r.lo = a.range.hi;
  }
  return true;
}

// Things taken out of the state under the lock whose destructors or callbacks must run without it.
struct Detached {
  std::vector<std::shared_ptr<const void>> values;   // only to be destroyed
  std::vector<Watched> watches;
  std::vector<std::shared_ptr<Ledger::Shadow>> shadows;
};

void detach_facts(State& s, Entry& e, Range r, Detached* out) {
  std::erase_if(e.facts, [&](std::list<Fact>::iterator f) {
    if (!f->key.range.overlaps(r)) return false;
    out->values.push_back(std::move(f->value));
    s.fact_bytes -= f->bytes;
    s.facts.erase(f);
    s.knowledge.fetch_sub(1, std::memory_order_relaxed);
    return true;
  });
}
void detach_watches(State& s, Entry& e, Range r, Detached* out) {
  std::erase_if(e.watches, [&](Watched& w) {
    if (!w.range.overlaps(r)) return false;
    out->watches.push_back(std::move(w));
    s.knowledge.fetch_sub(1, std::memory_order_relaxed);
    return true;
  });
}
void detach_shadows(State& s, Entry& e, Range r, Detached* out) {
  std::erase_if(e.shadows, [&](std::shared_ptr<Ledger::Shadow>& x) {
    if (!x->range().overlaps(r)) return false;
    out->shadows.push_back(std::move(x));
    s.knowledge.fetch_sub(1, std::memory_order_relaxed);
    return true;
  });
}

void materialise_all(State& s, const std::vector<std::shared_ptr<Ledger::Shadow>>& shadows) {
  for (const auto& x : shadows) {
    x->materialise();
    s.materialised.fetch_add(1, std::memory_order_relaxed);
  }
}

// The bytes of r are about to change. Watches see the old contents, so shadows are written back first; one that is overwritten completely is only dropped.
void before_write(State& s, uint64_t id, Range r, bool covers) {
  // Callbacks may use the ledger themselves. So take things out under the lock, call them without it, and look again until nothing is left.
  for (;;) {
    Detached out;
    {
      std::lock_guard lock(s.mu);
      Entry* e = s.find(id);
      if (!e) return;
      detach_shadows(s, *e, r, &out);
      const bool watched = std::any_of(e->watches.begin(), e->watches.end(), [&](const Watched& w) { return w.range.overlaps(r); });
      if (covers && !watched) {
        std::erase_if(out.shadows, [&](std::shared_ptr<Ledger::Shadow>& x) {
          if (!r.contains(x->range())) return false;
          out.values.push_back(std::move(x));
          return true;
        });
      }
      if (out.shadows.empty()) {
        detach_facts(s, *e, r, &out);
        detach_watches(s, *e, r, &out);
      }
    }
    if (out.shadows.empty() && out.watches.empty()) return;
    materialise_all(s, out.shadows);
    for (const Watched& w : out.watches) w.watch->before_change(intersect(w.range, r));
  }
}

// The ranges of all allocations that something is known about.
std::vector<Range> known_ranges(State& s) {
  std::vector<Range> v;
  std::lock_guard lock(s.mu);
  for (const auto& [id, e] : s.entries) if (!e.facts.empty() || !e.shadows.empty() || !e.watches.empty()) v.push_back(e.range);
  return v;
}

bool may_have_shadow(const AllocInfo& a) { return !host_writable(a.flags) && arena_window().contains(a.range); }  // not registered memory

}  // namespace

Ledger& Ledger::get() { static Ledger l; return l; }

// ---- versions ----------------------------------------------------------------------------------------------------------------

uint64_t Ledger::version(Range r) const {
  AllocInfo a;
  if (!find_known(r, &a) || host_writable(a.flags)) return 0;
  State& s = state();
  const uint64_t v = std::max(a.id, s.everything.load(std::memory_order_acquire));
  std::lock_guard lock(s.mu);
  const Entry* e = s.find(a.id);
  if (!e) return v;
  return e->host_may_write(r) ? 0 : std::max(v, e->version(r));
}

void Ledger::note_write(Range r, bool covers) {
  State& s = state();
  s.writes.fetch_add(1, std::memory_order_relaxed);
  const bool all = for_each_part(r, [&](const AllocInfo& a, Range part) {
    if (!idle()) before_write(s, a.id, part, covers);
    if (host_writable(a.flags)) return;
    std::lock_guard lock(s.mu);
    Entry& e = s.entry_of(a);
    e.end_host_writes(part);
    e.set_version(part, new_stamp());
  });
  if (!all) ledger_note_everything();
}

void Ledger::note_free(Range r) {
  AllocInfo a;
  if (!arena_find(r.lo, &a)) return;
  State& s = state();
  Detached out;
  {
    std::lock_guard lock(s.mu);
    Entry* e = s.find(a.id);
    if (!e) return;
    detach_facts(s, *e, a.range, &out);
    detach_watches(s, *e, a.range, &out);
    detach_shadows(s, *e, a.range, &out);
  }
  // What a shadow stands for dies with the memory, unless a watch still wants to see it.
  if (!out.watches.empty()) materialise_all(s, out.shadows);
  for (const Watched& w : out.watches) w.watch->before_change(w.range);
  std::lock_guard lock(s.mu);
  s.entries.erase(a.id);
}

bool Ledger::idle() const { return state().knowledge.load(std::memory_order_relaxed) == 0; }

void Ledger::note_unknown() {
  GW_CHECK_INTERNAL(idle());
  state().everything.store(new_stamp(), std::memory_order_release);
}

void Ledger::begin_host_write(Range r) {
  note_write(r, false);
  State& s = state();
  s.host_writes.fetch_add(1, std::memory_order_relaxed);
  for_each_part(r, [&](const AllocInfo& a, Range part) {
    if (host_writable(a.flags)) return;
    std::lock_guard lock(s.mu);
    s.entry_of(a).host_writes.push_back(part);
  });
}

// ---- facts -------------------------------------------------------------------------------------------------------------------

std::shared_ptr<const void> Ledger::find(const FactKey& k) const {
  AllocInfo a;
  State& s = state();
  if (!idle() && find_known(k.range, &a) && !host_writable(a.flags)) {
    std::lock_guard lock(s.mu);
    if (const Entry* e = s.find(a.id)) {
      for (const auto& f : e->facts) {
        if (!(f->key == k)) continue;
        s.facts.splice(s.facts.begin(), s.facts, f);
        s.hits.fetch_add(1, std::memory_order_relaxed);
        return f->value;
      }
    }
  }
  s.misses.fetch_add(1, std::memory_order_relaxed);
  return nullptr;
}

void Ledger::put(const FactKey& k, std::shared_ptr<const void> value, size_t bytes) {
  AllocInfo a;
  if (!value || bytes > fact_budget() || version(k.range) == 0 || !find_known(k.range, &a)) return;
  State& s = state();
  Detached out;                      // destroyed after the lock has been released
  std::lock_guard lock(s.mu);
  auto drop = [&](std::list<Fact>::iterator f) {
    std::erase(s.entries.at(f->alloc).facts, f);
    out.values.push_back(std::move(f->value));
    s.fact_bytes -= f->bytes;
    s.facts.erase(f);
    s.knowledge.fetch_sub(1, std::memory_order_relaxed);
  };
  Entry& e = s.entry_of(a);
  const auto same = std::find_if(e.facts.begin(), e.facts.end(), [&](const auto& f) { return f->key == k; });
  if (same != e.facts.end()) drop(*same);
  while (!s.facts.empty() && s.fact_bytes + bytes > fact_budget()) drop(std::prev(s.facts.end()));
  s.facts.push_front({k, std::move(value), bytes, a.id});
  e.facts.push_back(s.facts.begin());
  s.fact_bytes += bytes;
  s.knowledge.fetch_add(1, std::memory_order_relaxed);
}

uint32_t Ledger::new_kind(const char*) {
  static std::atomic<uint32_t> n{0};
  return ++n;
}

// ---- shadows and watches -------------------------------------------------------------------------------------------------------

void Ledger::set_shadow(std::shared_ptr<Shadow> x) {
  const Range r = x->range();
  State& s = state();
  AllocInfo a;
  if (!find_known(r, &a) || !may_have_shadow(a)) return x->materialise();
  // Older shadows of the same bytes: those the new one covers are obsolete; others hold bytes outside of r that must not get lost.
  Detached out;
  {
    std::lock_guard lock(s.mu);
    Entry& e = s.entry_of(a);
    e.end_host_writes(r);
    detach_shadows(s, e, r, &out);
  }
  std::erase_if(out.shadows, [&](const std::shared_ptr<Shadow>& old) { return r.contains(old->range()); });
  materialise_all(s, out.shadows);
  std::lock_guard lock(s.mu);
  s.entry_of(a).shadows.push_back(std::move(x));
  s.knowledge.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<Ledger::Shadow> Ledger::shadow(Range r) const {
  AllocInfo a;
  if (idle() || !find_known(r, &a)) return nullptr;
  State& s = state();
  std::lock_guard lock(s.mu);
  if (const Entry* e = s.find(a.id)) {
    for (const auto& x : e->shadows) if (x->range().overlaps(r)) return x;
  }
  return nullptr;
}

void Ledger::watch(Range range, std::shared_ptr<Watch> w) {
  AllocInfo a;
  // The host may change such memory without a word, so the only moment at which the old bytes are certainly there is now.
  if (!find_known(range, &a) || !may_have_shadow(a)) return w->before_change(range);
  State& s = state();
  std::lock_guard lock(s.mu);
  s.entry_of(a).watches.push_back({range, std::move(w)});
  s.knowledge.fetch_add(1, std::memory_order_relaxed);
}

void Ledger::materialise(Range r) {
  State& s = state();
  if (idle() && !s.host_writes.load(std::memory_order_relaxed)) return;
  const bool all = for_each_part(r, [&](const AllocInfo& a, Range part) {
    Detached out;
    {
      std::lock_guard lock(s.mu);
      Entry* e = s.find(a.id);
      if (!e) return;
      detach_shadows(s, *e, part, &out);
      e->end_host_writes(part);
    }
    materialise_all(s, out.shadows);
  });
  if (all) return;
  // An access to anything: bring all of memory up to date.
  for (const Range known : known_ranges(s)) materialise(known);
  std::lock_guard lock(s.mu);
  for (auto& [id, e] : s.entries) e.end_host_writes(e.range);
}

Ledger::Counters Ledger::counters() const {
  const State& s = state();
  std::lock_guard lock(s.mu);
  return {s.writes, s.hits, s.misses, s.fact_bytes, s.materialised};
}

// ---- for the runtime -------------------------------------------------------------------------------------------------------------

void ledger_note_everything() {
  State& s = state();
  // Materialising one shadow may run a launch that makes others obsolete or changes watched memory, so look again until nothing is left.
  while (!Ledger::get().idle()) for (const Range r : known_ranges(s)) Ledger::get().note_write(r, false);
  if (s.host_writes.load(std::memory_order_relaxed)) {
    std::lock_guard lock(s.mu);
    for (auto& [id, e] : s.entries) e.end_host_writes(e.range);
  }
  Ledger::get().note_unknown();
}

void ledger_materialise_for_host(Range r) {
  State& s = state();
  if (Ledger::get().idle()) return;
  const bool all = for_each_part(r, [&](const AllocInfo& a, Range part) {
    Detached out;
    {
      std::lock_guard lock(s.mu);
      Entry* e = s.find(a.id);
      if (e) detach_shadows(s, *e, part, &out);
    }
    materialise_all(s, out.shadows);
  });
  if (!all) for (const Range known : known_ranges(s)) ledger_materialise_for_host(known);
}

void ledger_abandon(uint64_t alloc_id) {
  State& s = state();
  Detached out;
  std::lock_guard lock(s.mu);
  Entry* e = s.find(alloc_id);
  if (!e) return;
  detach_facts(s, *e, e->range, &out);
  s.entries.erase(alloc_id);
}

}  // namespace gw::rt
