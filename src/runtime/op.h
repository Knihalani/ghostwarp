// op.h - the operation log. FROZEN CONTRACT. Module: runtime; read by planner.
//
// Each device has ONE log: a ring in submission order. Submission order satisfies every stream order, so an executor that runs operations in
// order is always correct; one that reorders must prove that no conflicting pair is swapped and that EventWait/HostFn/Fence semantics hold.
#pragma once
#include <atomic>
#include <cstdint>

#include "base/abi.h"
#include "base/types.h"
#include "jit/plan.h"

namespace gw::rt {

using StreamId = uint32_t;           // 0 = default stream

enum class OpKind : uint8_t {
  Launch,                            // one kernel launch
  LaunchLoop,                        // a recorded stream of launches, compressed: see LaunchLoop
  Native,                            // gwLaunchNative
  Copy, Copy2D, Set,
  Free,                              // return an allocation to the arena; commutes with everything that does not touch it
  Unregister,                        // likewise, for registered memory (gwMemUnregisterAsync)
  HostFn,                            // opaque: a full barrier for reordering. Run it with OpLog::run_host_fn when everything before it has retired
  EventRecord,                       // timing events are fences for fusion; GW_EVENT_NO_TIMING events are only completion marks
  EventWait,                         // a no-op in a total order; kept for diagnostics
};

struct LaunchOp {
  jit::LaunchPlan* plan;
  GwLaunch launch;                   // launch.params points into the log's parameter ring, 64-byte aligned, valid until the op retires. The grid of the
                                     // launch is launch.grid, not plan->grid (see any_grid)
};

// Iteration i in [0, iters) launches body[0..period) in order. The parameter block of body[k], padding zeroed, cut into 8-byte words, has word w equal to
// first[w] + i * stride[w] in 64-bit arithmetic: exactly what gw_fast_recorded compared. The whole loop is repeated `reps` times. At most 128 bytes of parameters.
// Plans are never any_grid(). The recorder does not look at footprints: a loop whose kernels may write a variable in which one of them has Const slots must be
// run launch by launch, because the slot values change on the way (planner/graph.h).
struct LaunchLoop {
  static constexpr uint32_t kMaxPeriod = 64;
  uint32_t period;
  uint64_t iters, reps;
  struct Item { jit::LaunchPlan* plan; uint32_t nwords; uint64_t first[GW_FAST_WORDS]; int64_t stride[GW_FAST_WORDS]; } body[kMaxPeriod];
};

struct Op {
  OpKind kind;
  uint8_t event_timing = 0;          // EventRecord
  bool staged = false;               // Copy: src points into the log's parameter ring, so its bytes are already final and the planner may look at them
  uint32_t contract = 0;             // relaxations allowed for this operation
  StreamId stream = 0;
  uint64_t epoch = 0;                // position in its stream
  uint64_t seq = 0;                  // position in the log
  uint64_t submit_ns = 0;            // only with GW_PROFILE / GW_TRACE
  union {
    LaunchOp launch;
    LaunchLoop* loop;                // owned by the log until the op retires
    struct { gwNativeFn fn; void* ctx; const gwSpan* spans; uint32_t nspans; } native;  // ctx and spans live in the parameter ring
    struct { void* dst; const void* src; size_t bytes; size_t dpitch, spitch, height; } copy;
    struct { void* dst; uint32_t value, value_bytes; size_t count; } set;
    struct { void* p; } free;        // Free, Unregister
    struct { void (*fn)(void*); void* user; } host;
    struct { gwEvent event; uint64_t generation; } event;
  };
  Op() : kind(OpKind::HostFn), host{nullptr, nullptr} {}
};

// Read side of the ring, used by the executor, which leads (rt::Lead).
class OpLog {
 public:
  virtual uint64_t head() const = 0;           // seq of the oldest operation that has not retired
  virtual uint64_t tail() const = 0;           // one past the newest submitted; grows concurrently
  virtual Op& at(uint64_t seq) = 0;            // head() <= seq < tail()
  // Operations [head, seq) are complete: completes epochs and events, frees their parameter storage. fault != 0 makes the error sticky; every
  // launch, native op and copy after a sticky error is retired without running.
  virtual void retire_to(uint64_t seq, uint64_t fault) = 0;
  virtual bool failed() const = 0;             // an error is sticky
  // Runs the HostFn at head() and retires it. While the function runs, this thread does not lead and holds no engine lock, so other host threads can submit, and the
  // function may take a lock (Python's, for example) that a submitting thread holds. The log makes sure that nobody else runs it or anything behind it.
  virtual void run_host_fn() = 0;

 protected:
  ~OpLog() = default;
};

}  // namespace gw::rt
