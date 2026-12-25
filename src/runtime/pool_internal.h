// pool_internal.h - the thread pool behind pool.h, and the hooks the device needs. Private to src/runtime.
//
// How a region runs
//   Every slot has a mailbox: one cache line (plus its neighbour, which the prefetcher brings along) that carries everything between two threads.
//     range  gen | begin | end   chunks of region `gen` that are still to be claimed from this slot. The leader posts it, the owner takes chunks from the front,
//                                thieves take the upper half. Both claim with a compare-and-swap that includes the region number.
//     done   gen | flags | count chunks of region `gen` that this slot has finished. Written by the slot, read by the leader.
//     job    what to run
//   One line each way per worker and region is the minimum; a broadcast line plus separate completion lines measured 335 ns where mailboxes took 233.
//
// Why it is safe
//   The leader publishes region g+1 only when all chunks of region g have finished. So whoever holds an unfinished chunk of g can read the job in the mailbox
//   it came from, although the job is not atomic; and whoever claims nothing reads nothing. A thread that slept through several regions finds a newer number or an
//   empty range and goes back to waiting: nobody ever waits for a thread that holds no chunk. The region number has 32 bits; a wrong match would need a
//   thread that stops between a load and the compare-and-swap for exactly 2^32 regions.
#pragma once
#include <atomic>
#include <cstdint>

#include "runtime/fork.h"
#include "runtime/pool.h"
#include "runtime/thread_state.h"

namespace gw::rt {

class Pool {
 public:
  static Pool& get();                // starts the threads on first use

  uint32_t slots() const { return slots_; }
  // Leader only, nchunks > 0. team: every chunk gets a slot of its own, because chunks wait for each other.
  Fault run(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt, bool team = false);
  // For the host thread at slot 0 while a pool thread leads: take part in whatever region is running. False if there was nothing to do.
  bool help();

  // A chunk of the region that is running has failed. Meaningful to threads that hold a chunk, and to the leader.
  Fault failure() const { return failure_.load(std::memory_order_relaxed); }

  // Called again and again by one idle worker, the sentinel (slot 1), while it spins. `asleep` is true on the last call before the thread sleeps: then nothing that is
  // pending may be left behind, and wake_sentinel() must follow anything that is submitted later.
  enum class Idle : uint8_t {
    Nothing,                         // nothing to do
    Watch,                           // nothing to do yet, and nobody will wake us when there is: sleep only for a moment
    Busy                             // did something, or will soon: do not sleep
  };
  using IdleHook = Idle (*)(bool asleep);
  void set_idle_hook(IdleHook hook) { idle_hook_.store(hook, std::memory_order_release); }
  // For whoever has just made work for the idle hook visible.
  void wake_sentinel();

  void set_background(uint32_t n) { background_.store(n, std::memory_order_relaxed); }
  double threshold_ns() const { return threshold_ns_.load(std::memory_order_relaxed); }
  // Leader only, before a region.
  bool threshold_is_due() const { return regions_.load(std::memory_order_relaxed) >= next_measurement_; }
  void refine_threshold();
  void count_inline_run() { inline_runs_.store(inline_runs_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }  // leader only
  void count_fault() { faults_.fetch_add(1, std::memory_order_relaxed); }
  PoolCounters counters() const;

  // The host thread at slot 0 while a pool thread leads (0 = nobody). Regions give it a part.
  std::atomic<uint32_t>& helper_seat() { return helper_seat_; }

 private:
  struct Job {
    RegionFn fn;
    void* ctx;
    uint32_t grain, mxcsr;
    uint32_t nchunks;                // of the whole region, for the random schedule
    bool may_steal;                  // some slot has more than one chunk, or not all slots have one
  };
  struct alignas(128) Mailbox {
    std::atomic<uint64_t> range{0};
    std::atomic<uint64_t> done{0};
    Job job{};
  };
  static_assert(offsetof(Mailbox, job) + sizeof(Job) <= 64);
  // Bookkeeping of the thread that owns the slot. Not automatic variables, because work() reads them after a longjmp.
  struct alignas(128) Private {
    uint32_t seen = 0;               // the last region that this slot has found in its mailbox
    uint32_t gen = 0;                // the last region of which this slot has run chunks,
    uint32_t finished = 0, flags = 0;  // how many, and their MXCSR flags
    uint32_t begin = 0, end = 0;     // chunks being run
    uint64_t random = 0;             // state of the generator for GW_SCHED_SEED
    std::atomic<uint64_t> steals{0}, sleeps{0};
  };
  struct Claim { uint32_t gen, begin, end; };

  Pool();
  static Pool& instance();           // without starting it
  void start();
  double measure_threshold();
  static void* worker_entry(void* self_and_slot);
  void worker(uint32_t slot);
  uint32_t await_post(uint32_t slot);
  bool sleep(uint32_t slot);         // returns true if there is new work to wait for

  bool claim_own(uint32_t slot, uint32_t gen, uint32_t grain, Claim* c);
  bool steal_one(uint32_t slot, uint32_t invitation);
  void work(uint32_t slot, const Job& job, Claim c);
  void run_chunks(const Job& job, uint32_t gen, uint32_t begin, uint32_t end, uint32_t slot);
  void publish_done(uint32_t slot);
  bool complete(uint32_t gen, uint32_t nchunks, uint32_t* flags) const;
  uint32_t random(uint32_t slot, uint32_t below);

  // Read by every worker while it waits. Nothing here is written while regions run: one leader-written field on such a line doubled the cost of a region.
  alignas(128) uint32_t slots_ = 1;
  uint64_t seed_ = 0;
  uint64_t steal_delay_ = 0, yield_after_ = 0, sleep_after_ = 0;  // in TSC ticks
  std::atomic<uint32_t> background_{0};
  std::atomic<IdleHook> idle_hook_{nullptr};
  std::atomic<double> threshold_ns_{1e18};  // with one slot nothing gains from a region

  alignas(128) std::atomic<uint32_t> sleepers_{0};  // threads that sleep or are about to
  std::atomic<uint32_t> wake_word_{0};              // what they sleep on
  std::atomic<uint32_t> sentinel_sleeps_{0};
  std::atomic<uint32_t> helper_seat_{0};

  alignas(128) std::atomic<Fault> failure_{0};

  // Written by the leader.
  alignas(128) uint32_t gen_ = 0;
  std::atomic<uint64_t> regions_{0}, inline_runs_{0};
  uint64_t next_measurement_ = 1024;  // in regions
  alignas(128) std::atomic<uint64_t> faults_{0};
  std::atomic<uint32_t> present_{0};  // workers that have started
  std::atomic<bool> gate_open_{false};

  Mailbox mailbox_[kMaxSlots];
  Private private_[kMaxSlots];
};

// The lead. Lead (pool.h) is the blocking interface; the device also needs these.
bool try_lead();                     // recursive like Lead
// Waits for the lead, helping whoever has it. Returns false, without the lead, as soon as done(arg) is true. done may be null.
bool lead_unless(bool (*done)(void*), void* arg);
void release_lead();
// Gives the lead away completely and takes it back: for host functions, which run without any lock. The return value belongs into the second call.
uint32_t suspend_lead();
void resume_lead(uint32_t depth);

// A thread of our own that acts like a host thread (slot 0): it runs host functions when no host thread is waiting for them, starts deferred work if there is no pool
// thread to do so, and fills slot 0 in teams that a pool thread leads. Started on first use.
void service_post(void (*fn)(void*), void* arg);  // runs fn(arg) after everything posted before

// Worker memory and tiles.
void allocate_worker_contexts(uint32_t n);
void release_tiles();                // of the calling thread, if a configuration is loaded
void warm_up_tiles();                // the first tile instruction of a thread takes 37 us: do it at start-up

}  // namespace gw::rt
