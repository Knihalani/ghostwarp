// pool.h - the one thread pool of the process. FROZEN CONTRACT. Module: runtime. Used by planner, dense, prim, llm and the C API.
//
// Slots. Slots 1..num_slots()-1 are pool threads, never destroyed. Slot 0 is a host thread: the one that leads, or, while a pool thread leads, the first host
// thread that waits for it and helps. It belongs to at most one host thread at a time. Each slot owns its WorkerCtx.
//
// Leading. Regions are opened by one thread at a time: the holder of `Lead`. That right also covers the use of its slot's scratch memory between
// regions, and it is the device executor lock. See class Lead.
//
// Regions are chunk loops. Chunks are partitioned statically (equal ranges per slot, the same slot gets the same range for the same nchunks, which
// gives L2 affinity across consecutive regions), then idle slots steal the upper half of a victim's range.
//
// Rules for region functions
//   - May run on any slot, several times per region with disjoint ranges.
//   - May be abandoned at any memory access: a fault unwinds with longjmp, skipping destructors. Do not hold locks, heap memory or C++ objects with
//     destructors across code that touches guest memory.
//   - Never wait for another chunk of the same region: with fewer CPUs than slots the partner may not have started. Use run_team for that, or
//     RegionOptions::ascending if a chunk waits only for chunks with lower numbers.
//   - May call parallel_for / run_team: they run inline on the calling slot. May not launch, copy, synchronise or construct a Lead.
#pragma once
#include <cstddef>
#include <cstdint>

#include "base/abi.h"
#include "base/types.h"

namespace gw::rt {

inline constexpr uint32_t kMaxSlots = 256;

uint32_t num_slots();                // GW_THREADS or cpu().slots; fixed after the first call; starts the pool
// The slot whose WorkerCtx the calling thread owns. A pool thread: always its own number, inside and outside regions, also when it leads a deferred drain. A
// host thread: 0, which means something only while it leads or helps. Library kernels find their packing buffers through it, in serial parts too.
uint32_t current_slot();
bool in_region();
WorkerCtx& worker_ctx(uint32_t slot);

// The exclusive right to open regions and to use worker memory outside them. Blocks until no other thread leads; recursive per thread.
//   - parallel_for, run_inline and run_team called outside a region take it by themselves for their duration.
//   - The device holds it while an executor runs (Executor::drain, run_now, admit) and for that time only. It is the "executor lock".
//   - Code that opens several regions and keeps something in scratch or frame memory from one to the next must hold it across all of them. dense, prim and llm
//     entry points do so for the whole call; so host threads may call them at any time, and they take turns.
//   - Never acquire it inside a region or while holding any lock of the engine other than an API handle table.
class Lead {
 public:
  Lead();
  ~Lead();
  Lead(const Lead&) = delete;
  Lead& operator=(const Lead&) = delete;
  uint32_t slot() const { return slot_; }  // == current_slot()

 private:
  uint32_t slot_;
};

// Grow shared/frame/scratch of all slots to at least these sizes. Leader only, outside regions. GW_ERROR_OUT_OF_MEMORY on failure. Never shrinks.
gwResult reserve_worker_memory(size_t shared, size_t frame, size_t scratch);

// How a region ended. Bit 0 set: memory fault at address (f & ~1). Bit 0 clear and f != 0: trap or assert, code = f >> 1.
using Fault = uint64_t;
inline constexpr Fault kNoFault = 0;
constexpr Fault fault_at(uintptr_t address) { return uint64_t(address) | 1; }
constexpr Fault fault_trap(gwResult code) { return uint64_t(uint32_t(code)) << 1; }
constexpr gwResult fault_code(Fault f) { return f == 0 ? GW_OK : (f & 1) ? GW_ERROR_ILLEGAL_ADDRESS : gwResult(f >> 1); }

struct RegionOptions {
  uint32_t mxcsr = 0x1F80;           // loaded around fn on every participating thread
  bool ascending = false;            // chunks start in ascending order (one shared counter, no stealing, no random schedule), so a chunk may wait for
                                     // lower-numbered ones: may_spin kernels
  uint32_t* fp_flags = nullptr;      // if set: receives the MXCSR exception flags (bits 0..5) raised in the region, OR of all slots. Bit 1 (denormal operand) and
                                     // bit 4 (underflow) mean that denormals occurred. Costs nothing: MXCSR is written at both ends anyway
};

using RegionFn = void (*)(void* ctx, uint32_t chunk_begin, uint32_t chunk_end, uint32_t slot);
// Runs fn over chunks [0, nchunks), at most `grain` chunks per call, and waits. ctx must stay valid until it returns. After a fault the remaining
// chunks are skipped. nchunks <= 65535.
// Fork + join costs about half a microsecond on 4 cores when workers are spinning; below ~1.5 us of work call run_inline.
Fault parallel_for(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt = {});
// Same containment of faults and MXCSR, on the calling thread only: fn(ctx, 0, nchunks, slot).
Fault run_inline(uint32_t nchunks, RegionFn fn, void* ctx, const RegionOptions& opt = {});

// A team: exactly `ranks` threads run fn at the same time and may wait for each other. For sequences of short dependent launches, wavefronts and time tiles:
// one fork and join for all of them. ranks <= num_slots(). If fewer CPUs are available, waiting yields instead of spinning.
// fn may run guest code. A fault is contained as in parallel_for: it poisons the team, and the other ranks unwind (longjmp) at their next wait, steal, post or
// await; the rules for region functions apply.
class Team {
 public:
  virtual void wait(uint32_t rank) = 0;                 // barrier: all ranks arrive before any leaves
  virtual bool steal(uint32_t* index, uint32_t limit) = 0;  // shared counter: next index below limit; reset by wait()
  // Progress of single ranks, one cache-line transfer instead of a barrier: post(r, s) says that rank r has finished all steps below s (never decreasing);
  // await(r, s) returns when that is so. What r wrote before the post is visible after the await. Not reset by wait().
  virtual void post(uint32_t rank, uint64_t step) = 0;
  virtual void await(uint32_t rank, uint64_t step) = 0;

 protected:
  ~Team() = default;
};
using TeamFn = void (*)(void* ctx, uint32_t rank, uint32_t ranks, Team& team);
Fault run_team(uint32_t ranks, TeamFn fn, void* ctx, const RegionOptions& opt = {});

// `n` threads outside the pool are busy (the compile thread). Regions then plan for num_slots() - n slots, at least one; the last n workers yield their CPU
// and take part only by stealing. Any thread.
void set_background_threads(uint32_t n);

// Make tile configuration `id` current on the calling thread; a no-op if it already is. Ids are small integers for distinct 64-byte palettes, obtained
// once from amx_register_config(). Tiles are released at region end on slot 0 and never on workers. Only if isa() == Isa::Amx.
uint32_t amx_register_config(const void* config64);
void amx_use_config(uint32_t id);

// Break-even point measured at start-up: work shorter than this (ns, on one core) is faster inline.
double parallel_threshold_ns();

struct PoolCounters { uint64_t regions, inline_runs, steals, sleeps, faults; };
PoolCounters pool_counters();

}  // namespace gw::rt
