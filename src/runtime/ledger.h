// ledger.h - what the engine knows about the contents of device memory. FROZEN CONTRACT. Module: runtime.
//
// Every executed operation is announced here, so "these bytes have not changed since" is a comparison of integers. Planner passes hang three
// kinds of knowledge on it: facts (min/max, all-zero, constant along an axis, packed copies, a memo table of a launch), and shadows (the current value lives
// elsewhere in another layout and memory itself is stale).
//
// Only memory that the host cannot change behind our back takes part. For allocations with rt::host_writable(flags) (GW_MEM_HOST, GW_MEM_MANAGED, or
// escaped through GW_HOST_KEEP) and for memory the arena does not know, version() is always 0 and put() and set_shadow() do nothing but, for a shadow, materialise it.
//
// Threading: all functions are called by the thread that leads (rt::Lead), except version() and find(), which any thread may call; those may miss
// concurrent updates, so decisions that matter are made by the leader.
#pragma once
#include <cstdint>
#include <memory>

#include "base/types.h"

namespace gw::rt {

class Ledger {
 public:
  static Ledger& get();

  // --- versions. Granularity is a block of at most 64 KB inside one allocation: a write to a part of a block bumps the whole block.
  // Newest version of any block overlapping r; 0 = unknown, always treat it as "changed": see above, and begin_host_write.
  // Equal nonzero values at two times mean: not a byte of r was written in between.
  uint64_t version(Range r) const;
  // Must be called before the operation that writes r runs (the executor does it for every op; actions do it for writes of their own).
  // Drops facts and shadows it overlaps: a shadow is first materialised unless `covers` says that every byte of r is overwritten.
  void note_write(Range r, bool covers);
  void note_free(Range r);           // forget everything, without materialising

  // Nothing is known about any memory: no shadow, no watch, no fact alive. One load.
  bool idle() const;
  // Something may have been written anywhere: every version changes, in O(1). Only legal when idle(). This is how short launches stay cheap: run_now calls it
  // instead of evaluating a footprint when the ledger is idle, and the runtime calls it once for any number of immediate launches (ghostwarp/fastpath.h).
  void note_unknown();
  // The host got write permission (gwHostAccess with GW_WRITE): like note_write(r, false), and version(r) stays 0 until the next note_write or materialise that
  // overlaps r, which is the next operation known to touch it. note_unknown does not end it.
  void begin_host_write(Range r);

  // --- facts: immutable values attached to a range at its present version.
  struct FactKey { uint32_t kind = 0; Range range; uint64_t param = 0; bool operator==(const FactKey&) const = default; };
  // Null if absent or if range changed since. Kinds are registered with new_kind so that passes cannot collide.
  std::shared_ptr<const void> find(const FactKey& k) const;
  void put(const FactKey& k, std::shared_ptr<const void> value, size_t bytes);  // bytes: for the budget; least recently used facts are dropped
  static uint32_t new_kind(const char* name);

  // --- shadows: the bytes of `range` in memory are stale; the truth is in the object.
  class Shadow {
   public:
    virtual ~Shadow() = default;
    virtual Range range() const = 0;
    virtual void materialise() = 0;  // write the canonical bytes. May use parallel_for. Must not fail
  };
  void set_shadow(std::shared_ptr<Shadow> s);
  std::shared_ptr<Shadow> shadow(Range r) const;  // one that overlaps r, or null
  // A shadow may stand for a launch that has not run ("virtual buffer"): materialise() then runs it. Its inputs are protected with watches.

  // --- watches: called once by note_write / note_free before the first change of `range`, then dropped. Used for copy-on-write snapshots.
  class Watch {
   public:
    virtual ~Watch() = default;
    virtual void before_change(Range changed) = 0;  // may read the old bytes; may use parallel_for
  };
  void watch(Range range, std::shared_ptr<Watch> w);

  // Called by the executor before any operation or host access that reads r, unless the reader declared that it understands shadows. Const slots of a launch are
  // reads too: concretise() lists them.
  void materialise(Range r);

  struct Counters { uint64_t writes, fact_hits, fact_misses, facts_bytes, materialised; };
  Counters counters() const;
};

}  // namespace gw::rt
