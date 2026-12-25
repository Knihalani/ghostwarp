// device.h - submission, streams, events, and the hand-over to an executor. FROZEN CONTRACT. Module: runtime.
//
// The C API is a thin layer over this class. Submission decides between three paths:
//   inline   the log is empty and the launch is short (Admission::est_ns below parallel_threshold_ns, and trusted): run it now on the calling thread
//   direct   the log is empty and nobody would gain from waiting: hand it to the executor at once
//   defer    enqueue. Work starts when somebody waits, when the queued work exceeds ~50 us and the host has been quiet for ~20 us, when a flush or query asks for
//            it, or 2 ms after submission at the latest. An operation that WRITES GW_MEM_HOST memory starts at once; reading such memory is no reason to hurry.
// Which launches are worth deferring is the recorder's decision (launch streams that repeat, buffers that die young); GW_EAGER=1 turns it off.
//
// What the runtime knows about kernels. It never links jit. Everything it needs is plain data behind LaunchPlan: info (parameter layout, host-visible effects),
// mxcsr, globals, block. Questions that need an evaluation go to Executor::admit.
#pragma once
#include <cstdint>
#include <memory>

#include "analysis/footprint.h"
#include "base/status.h"
#include "runtime/op.h"
#include "runtime/pool.h"

namespace gw::rt {

struct Admission {
  double est_ns = 0;                 // expected single-core time (jit::estimate)
  bool trusted = false;              // jit::Estimate::trusted: false means never inline
  bool writes_host = true;           // may write GW_MEM_HOST memory. With an unknown footprint: whether any exists (ArenaStats::host_allocations)
  bool wants_company = false;        // of a kind that gains from being planned together with its neighbours
  bool worth_planning = false;       // long enough to be shown to the passes even if it is alone: a library routine may replace it
};

// Runs operations. The planner implements it; make_inorder_executor() is the trivial one used in runtime tests and for GW_PASSES=none.
// All functions are called by the leading thread: the device holds rt::Lead.
class Executor {
 public:
  virtual ~Executor() = default;
  // Run and retire everything in [log.head(), until). Called on slot `slot` == current_slot() (a host thread is 0, a pool thread leading asynchronously has its
  // own number), outside any region. May look beyond `until` (up to tail) and may run that too, but must not wait for
  // more. Must retire operations it has finished before starting long ones. Never throws.
  virtual void drain(OpLog& log, uint64_t until, uint32_t slot) = 0;
  // Run one launch now without going through the log (the inline and direct paths). 0 or a Fault. Announces its writes to the ledger: note_unknown() if the
  // ledger is idle, else analysis::write_hulls().
  virtual Fault run_now(const LaunchOp& op, uint32_t contract, uint32_t slot) = 0;
  // Decides between the paths above. Budget 50 ns for a plan seen before.
  virtual Admission admit(const LaunchOp& op) = 0;
  // Is the window worth keeping open? Asked when a sync is not yet needed: false = the queued operations gain nothing from company, start them.
  virtual bool wants_more(OpLog& log) { (void)log; return false; }
  // The kernel is about to be destroyed: drop everything derived from it (the planner passes this on to Pass::forget_kernel).
  virtual void forget_kernel(const jit::Kernel* k) { (void)k; }
};
// Runs launches with plan->cls->best, which must be set: it cannot compile. Tests of the runtime build plans with tests/support/fake_plan.h.
std::unique_ptr<Executor> make_inorder_executor();

enum class CopyMode : uint8_t {
  Async,       // gwMemcpy: unknown host memory is not touched after the call
  HostSource,  // gwMemcpyFromHost: src is not touched after the call, whatever it is
  Blocking,    // complete on return
};

class Device {
 public:
  static Device& get();              // starts pool, arena and executor on first use
  void set_executor(std::unique_ptr<Executor> e);  // drains first. The API layer installs planner::make_executor() at start-up

  // --- submission. All return submission errors; execution errors are sticky. params are copied. None of these, and nothing below that waits, may be called
  // where api_permitted() is false; the API layer checks and returns GW_ERROR_NOT_PERMITTED.
  gwResult launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, size_t bytes, StreamId s, uint32_t contract);
  // args[i] points at parameter i (plan->info->params says how large it is). stub_key: the host stub, or null. With one, the launch may be recorded, and
  // its plan published to the calling thread's fast path.
  gwResult launch_args(jit::LaunchPlan* plan, Dim3 grid, void* const* args, StreamId s, uint32_t contract, const void* stub_key);
  gwResult native(gwNativeFn fn, const void* ctx, size_t ctx_bytes, const gwSpan* spans, uint32_t n, StreamId s);
  gwResult copy(void* dst, const void* src, size_t bytes, StreamId s, CopyMode mode);
  gwResult copy2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, StreamId s, CopyMode mode);
  gwResult set(void* dst, uint32_t value, uint32_t value_bytes, size_t count, StreamId s, bool blocking);
  gwResult free_async(void* p, StreamId s);
  gwResult unregister_async(void* p, StreamId s);
  gwResult host_fn(void (*fn)(void*), void* user, StreamId s);

  // --- streams and events
  gwResult stream_create(StreamId* out);
  gwResult stream_destroy(StreamId s);
  gwResult stream_epoch(StreamId s, uint64_t* submitted, uint64_t* completed);
  gwResult flush();
  gwResult sync(StreamId s);         // returns the sticky error
  gwResult sync_all();
  gwResult query(StreamId s);
  // mode: GW_READ, GW_WRITE, GW_HOST_KEEP. Runs what r depends on, then Ledger::materialise and, for GW_WRITE, begin_host_write. GW_HOST_KEEP: arena_mark(kEscaped).
  gwResult host_access(Range r, uint32_t mode);
  gwResult event_create(gwEvent* out, uint32_t flags);
  gwResult event_destroy(gwEvent e);
  gwResult event_record(gwEvent e, StreamId s);
  gwResult event_query(gwEvent e);
  gwResult event_sync(gwEvent e);
  gwResult event_wait(StreamId s, gwEvent e);
  gwResult event_elapsed_ns(gwEvent a, gwEvent b, uint64_t* ns);

  // --- errors, plans of the fast path
  gwResult sticky_error() const;
  gwResult reset_errors();
  // Make the plan reachable from the calling thread's gw_tls.cache. Sets fast.key and fast.id. Does nothing if the plan has no inline entry, is any_grid(), or
  // already belongs to another stub. Of the two ways of the set the one used longer ago is replaced.
  void publish_fast_plan(jit::LaunchPlan* plan, const void* stub_key);
  // Remove the kernel's plans from all threads' caches and from the recorder. Drains if anything recorded refers to them. gwFunctionSetContract calls it: the caches
  // are keyed by stub and shape, not by contract.
  void drop_fast_plans(const jit::Kernel* k);
  void forget_kernel_plans(const jit::Kernel* k);  // before a program dies: drains, then drop_fast_plans and Executor::forget_kernel

 private:
  Device();
  struct Impl;
  std::unique_ptr<Impl> p_;
};

// False on a thread that is running a region function, a host function or a native operation.
bool api_permitted();

}  // namespace gw::rt
