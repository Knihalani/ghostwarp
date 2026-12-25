// device_impl.h - the machinery behind class Device. Private to src/runtime.
//
// Three kinds of threads run operations, always under rt::Lead:
//   - the submitting thread, right away, when nothing is pending and waiting would gain nothing;
//   - a host thread that waits for a result;
//   - the sentinel (worker 1), which finds pending work while it is idle. So deferred work starts even if the program never calls again.
// Host functions are special. They may block on a lock that a submitting host thread holds. So only a thread that waits in the API anyway runs them, or else the
// service thread; never a pool thread, which teams may be waiting for, and never a thread inside a submission.
#pragma once
#include <atomic>
#include <memory>

#include "runtime/device.h"
#include "runtime/fast_paths.h"
#include "runtime/pool_internal.h"
#include "runtime/ring_log.h"

namespace gw::rt {

struct Device::Impl {
  RingLog log;
  FastPaths fast{log};
  std::unique_ptr<Executor> executor = make_inorder_executor();
  const bool may_defer;              // there is a worker that starts deferred work, and the user has not forbidden it

  Impl();

  // --- the door. Every call that submits something, waits, or looks at a result begins here: the calling thread leaves its fast path, and launches that have been
  // recorded, by whatever thread, are put into the log, where the call can see them.
  enum class Call : uint8_t { Launch, Other };
  HostThread& enter(Call call = Call::Other);
  void catch_up(HostThread& me, Call call);
  bool harvest(bool whole_periods_only);
  void make_room();                  // waits until part of the log is free
  // Leader only: tells the ledger about immediate launches. Before anything that looks at versions.
  void announce_immediate_launches();

  // --- submission
  // What a non-launch operation demands of the moment at which it runs.
  enum class Start : uint8_t {
    Lazy,        // joins the window if one is open, else runs now
    Soon,        // somebody outside may be looking at the result
    BeforeReturn // the call returns when the operation has completed
  };
  gwResult launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, StreamId s, uint32_t contract, const void* stub);
  void observe(HostThread& me, const Op& op, const void* stub, const Admission* a, bool foreign);
  void offer_fast_path(HostThread& me, jit::LaunchPlan* plan, const void* stub, bool suitable);
  // Returns the position behind the operation.
  uint64_t submit(const Op& op, Start start, const void* payload = nullptr, size_t payload_bytes = 0);
  gwResult submit_copy(Op op, CopyMode mode);
  // Appends to the log and returns the position behind the operation. bind(op, storage) copies what the operation refers to and adjusts its pointers.
  template <class Bind> uint64_t append(Op op, size_t payload_bytes, const Bind& bind);
  uint64_t append(const Op& op) { return append(op, 0, [](Op&, char*) {}); }

  // --- execution
  enum class HostFns : bool { No, Yes };       // may this thread run them?
  void run_until(uint64_t position, HostFns host_fns);  // leader only. Returns early at a host function that this thread must not run or that is running
  void wait_until(uint64_t position, HostFns host_fns = HostFns::Yes, uint64_t deadline_ns = 0);
  // Makes sure that everything up to `position` starts soon, on another thread.
  void start_soon(uint64_t position);
  Pool::Idle idle_work(bool asleep); // the sentinel's hook
  void post_service();
  gwResult finish_window();          // for calls that show results to the program: returns the sticky error
  gwResult refuse(StreamId s) const; // GW_OK if operations on this stream are accepted

  static void at_exit();
  static void thread_ends(HostThread& me);
  static std::atomic<Impl*> instance;

  // --- when is it worth waiting for company?
  bool window_pays() const { return launches_per_window_.load(std::memory_order_relaxed) >= 1.5f; }
  void count_launches(uint32_t n) { window_launches_.fetch_add(n, std::memory_order_relaxed); }
  void end_window();
  // As long as one of the last launches wanted company, nobody gets immediate mode: those launches would run alone.
  static constexpr uint32_t kCompanyLasts = 128;

  // Positions behind the last pending operation that may write pinned memory, that may write memory that we know nothing about, and whose effect the program may
  // see in another way without calling us.
  std::atomic<uint64_t> pinned_writer{0}, foreign_writer{0}, other_effect{0};
  // GW_LAZY_SYNC=1: how much of the log a device sync has to wait for. Otherwise everything.
  uint64_t must_have_run() const;
  std::atomic<double> queued_ns{0};  // estimated work in the log

 private:
  // Everything before this position should run without further delay.
  std::atomic<uint64_t> urgent_{0};
  std::atomic<bool> service_posted_{false};
  std::atomic<uint32_t> window_launches_{0};
  std::atomic<float> launches_per_window_{4};    // optimistic: the first windows are kept open to see what comes
  // What the sentinel remembers from one look to the next.
  struct { uint64_t head = ~uint64_t(0), submitted = 0, head_since = 0, submitted_since = 0; } seen_;
};

inline void raise_to(std::atomic<uint64_t>& a, uint64_t v) {
  uint64_t old = a.load(std::memory_order_relaxed);
  while (old < v && !a.compare_exchange_weak(old, v, std::memory_order_release, std::memory_order_relaxed)) {}
}

template <class Bind> uint64_t Device::Impl::append(Op op, size_t payload_bytes, const Bind& bind) {
  for (;;) {
    {
      std::lock_guard guard(log);
      fast.exclude_others(fast.self());
      if (log.has_room(payload_bytes)) {
        bind(op, payload_bytes ? log.payload(payload_bytes) : nullptr);
        return log.push(op) + 1;
      }
    }
    make_room();
  }
}

}  // namespace gw::rt
