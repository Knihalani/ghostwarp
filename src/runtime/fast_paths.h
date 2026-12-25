// fast_paths.h - who may use the fast paths of ghostwarp/fastpath.h, and when. Private to src/runtime.
//
// Immediate mode belongs to at most one host thread, the owner (biased locking). The owner launches without any lock, as often as its last grant allows. Another
// thread that wants to submit takes the ownership away first: it sets gw_multi, runs membarrier(), and waits until the owner is not inside a launch. From then on
// everybody takes the slow path, until one thread has submitted for a while without competition. Before gw_multi is cleared again, every thread that ever
// had a grant must have been in the slow path, or be asleep in the kernel: a thread that has stopped between reading imm_left and writing it back would
// otherwise revive an old grant.
//
// Recording also belongs to one host thread at a time. The others may go on submitting: every slow path first moves what has been recorded into the log
// (harvest), so whatever happened before a submission is in front of it.
//
// "Locked" below means that the caller holds the lock of the log, which guards everything here that is not atomic.
#pragma once
#include <sys/types.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "ghostwarp/fastpath.h"
#include "runtime/launch_history.h"
#include "runtime/ring_log.h"

namespace gw::rt {

// A loop that a thread has recorded before, from its first launch on.
struct KnownLoop {
  LaunchPattern pattern;
  uint32_t disappointments = 0;      // runs in a row that were too short to be worth it
};

// A host thread that has submitted something. Only that thread uses the members, except where noted.
struct HostThread {
  static constexpr int64_t kFirstGrant = 64, kLargestGrant = 1 << 16, kSyncRefill = 8;
  static constexpr uint32_t kKnownLoops = 4;

  gwTls* const tls = &gw_tls;
  const pid_t tid;
  const bool registered;             // false: the thread is already ending and gets no fast path

  // Immediate mode
  std::atomic<int64_t> granted{0};   // what the last grant put into tls->imm_left; 0 once the thread has been in the slow path. Read by others
  int64_t next_grant = kFirstGrant;
  uint32_t company = 0;              // > 0: a recent launch gains from being planned together with others, so no grants yet
  std::unique_ptr<const gwFastPlan*[]> cache;  // what tls->cache points to. Locked

  // Recording
  LaunchHistory history;
  std::unique_ptr<KnownLoop> loops[kKnownLoops];  // the most recent first
  gwExpect* ring = nullptr;          // what tls->cur points into while recording
  uint32_t generation = 0;           // of the kernels that history and loops refer to
  uint32_t hold_off = 0;             // launches that must pass before the next attempt
  uint32_t failures = 0;

  HostThread(pid_t t, bool r) : tid(t), registered(r) {}
  ~HostThread();
  HostThread(const HostThread&) = delete;
};

class FastPaths {
 public:
  explicit FastPaths(RingLog& log);

  // The calling thread's entry. Registers the thread on its first call.
  HostThread& self();

  // ---- immediate mode
  // The calling thread is in the slow path: whatever was granted ends here. Returns true if the last grant was used up. No lock.
  bool end_grant(HostThread& me);
  // Locked, before every submission: from now on no other thread is in immediate mode.
  void exclude_others(const HostThread& me);
  // Locked, leading, with an empty log, an idle ledger and no error: lets the thread launch without asking. May decline.
  void grant(HostThread& me);
  // Immediate launches have written something since the last call. The leader asks before anything looks at versions.
  bool take_unannounced() { return unannounced_.load(std::memory_order_acquire) && unannounced_.exchange(false, std::memory_order_acq_rel); }

  // Locked: the caches of plans.
  void publish(HostThread& me, jit::LaunchPlan* plan, const void* stub);
  void unpublish(HostThread& me, const jit::LaunchPlan* plan);
  // Locked, others excluded: nobody finds plans of the kernel any more (null: of any kernel). Returns true if launches of it may have been recorded.
  bool forget_kernel(const jit::Kernel* k);

  // ---- recording
  bool recording() const { return recorder_.load(std::memory_order_acquire) != nullptr; }
  bool recording(const HostThread& t) const { return recorder_.load(std::memory_order_relaxed) == &t; }
  // Locked. Launches that are recorded but not in the log, and how many of them belong to the stream.
  uint64_t pending() const;
  uint64_t pending(StreamId s) const { return recording() && pattern_.step[0].stream == s ? pending() : 0; }
  double ns_per_launch() const { return ns_per_launch_; }  // locked; an estimate
  // Locked. The pattern was checked for launches that write pinned memory when it began, but a pointer that advances may arrive there later.
  bool may_reach_pinned_memory() const;
  // Locked. May the recording thread, if there is one, skip its device syncs?
  void set_lazy(bool on);

  // The slow path has seen a launch. When it sees a pattern, or the beginning of a known loop, it starts to record. Locked.
  void observe(HostThread& me, const SeenLaunch& l);
  // Locked. Moves recorded launches into the log: all, or as many as make whole iterations. Not complete if the log is full; call again when it has room.
  struct Harvest { uint64_t launches; bool complete; };
  Harvest harvest(bool whole_periods_only);
  // Locked, everything harvested, by the recording thread: something has come in between. stop: the pattern is over, else it may go on.
  void interrupt(HostThread& me, bool stop);
  // Locked. Ends the recording of another thread, if that thread is asleep. Returns true if nobody is recording afterwards.
  bool detach_sleeper();
  // Locked. The stream is about to be destroyed; nothing of it is pending.
  void forget_stream(StreamId s);

  // Locked: the calling thread ends. Everything is harvested.
  void remove(HostThread& me);

 private:
  void start(HostThread& me, const LaunchPattern& p, uint64_t from);
  void push_loop(uint64_t iterations);
  void push_single();
  static void disarm(HostThread& t);  // the thread's next launch matches nothing that it expects
  static bool rests(HostThread& t);
  bool take_over(const HostThread& me);

  RingLog& log_;
  std::vector<HostThread*> threads_;
  const bool immediate_allowed_, recording_allowed_;

  // Immediate mode
  HostThread* owner_ = nullptr;
  uint64_t shared_since_ = 0;        // TSC when gw_multi was set
  const HostThread* last_submitter_ = nullptr;
  uint32_t streak_ = 0;              // submissions in a row from last_submitter_
  std::atomic<bool> unannounced_{false};
  uint32_t next_id_ = 1;

  // Recording. The pattern does not change while a thread records.
  std::atomic<HostThread*> recorder_{nullptr};
  LaunchPattern pattern_;
  uint64_t count_at_start_ = 0;      // tls->count when the recording started
  uint64_t first_ = 0;               // index in the pattern of the first recorded launch
  uint64_t harvested_ = 0;           // launches moved into the log since the start
  uint64_t interrupted_at_ = 0;      // launches recorded when interrupt() was called last
  double ns_per_launch_ = 0;
  bool moves_pointers_ = false;      // some pointer parameter has a stride
  std::atomic<uint32_t> generation_{0};  // counts forget_kernel()
};

// What to do when a registered thread ends: move what it has recorded into the log, then call FastPaths::remove. Set by the device.
extern void (*g_host_thread_ends)(HostThread& t);

}  // namespace gw::rt
