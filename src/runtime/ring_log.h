// ring_log.h - the operation log of the device, with its streams, events and the sticky error. Private to src/runtime.
//
// Submitting threads append under a spin lock. The leading thread runs operations and retires them; it takes no lock for that, because only it moves `head`, and
// submitters never touch an operation between head and tail.
//
// A host function is a wall in the log: the executor sees nothing behind it (tail() stops in front of it) until the device has run it. So no executor can reorder across
// it, and none needs to know how to run it.
#pragma once
#include <immintrin.h>
#include <sched.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <string>

#include "base/status.h"
#include "runtime/op.h"
#include "runtime/pool.h"

// A gwEvent. Positions in the log are all that an event needs, because the log is a total order.
struct gwEvent_st {
  explicit gwEvent_st(uint32_t f) : flags(f) {}
  const uint32_t flags;
  std::atomic<uint32_t> owners{1};     // the user, and every record that is still in the log. The last one deletes it
  std::atomic<uint64_t> recorded{0};   // number of the latest record, 0 = never
  std::atomic<uint64_t> completed{0};  // number of the latest record that has completed
  std::atomic<uint64_t> time_ns{0};    // when it completed
  std::atomic<uint64_t> position{0};   // log position behind the latest record

  void complete(uint64_t record, uint64_t now) {
    time_ns.store(now, std::memory_order_relaxed);
    completed.store(record, std::memory_order_release);
  }
  void release() { if (owners.fetch_sub(1, std::memory_order_acq_rel) == 1) delete this; }
};

namespace gw::rt {

class SpinLock {
 public:
  void lock() {
    for (uint32_t i = 1; locked_.exchange(true, std::memory_order_acquire); i++) {
      while (locked_.load(std::memory_order_relaxed)) {
        if (i++ % 64) _mm_pause();
        else sched_yield();          // the owner may have lost its CPU
      }
    }
  }
  void unlock() { locked_.store(false, std::memory_order_release); }

 private:
  std::atomic<bool> locked_{false};
};

struct Stream {
  std::atomic<uint64_t> submitted{0}, completed{0};  // epochs
  uint64_t end = 0;                  // log position behind its last operation; guarded by the submission lock
  bool open = true;                  // false: destroyed, free for reuse when everything has completed
};

// The first execution error. Set by the leading thread, read by all.
class StickyError {
 public:
  gwResult code() const { return code_.load(std::memory_order_acquire); }
  // A synchronising call has returned the error, so from now on submissions return it, too.
  bool reported() const { return reported_.load(std::memory_order_relaxed); }
  void raise(gwResult code, std::string detail);
  gwResult report();                 // code(), with the detail set for the calling thread
  void clear();

 private:
  std::atomic<gwResult> code_{GW_OK};
  std::atomic<bool> reported_{false};
  std::mutex mu_;
  std::string detail_;
};

class RingLog final : public OpLog {
 public:
  static constexpr uint32_t kOps = 2048;                  // the ring
  static constexpr size_t kPayload = 4u << 20;            // bytes for parameters and staged copies
  static constexpr size_t kLargestPayload = 64u << 10;    // of one operation inside the ring; more goes to the heap
  static constexpr uint32_t kMaxStreams = 1u << 16;

  RingLog();

  // --- submitting threads. Everything up to push() with the lock held (std::lock_guard<RingLog>).
  void lock() { lock_.lock(); }
  void unlock() { lock_.unlock(); }
  bool has_room(size_t payload) const;
  // 64-byte aligned storage for the next operation, with 64 readable bytes behind it. Valid until that operation retires.
  char* payload(size_t bytes);
  // Fills in epoch, seq and submit_ns. Returns seq. count: how many operations of the stream it stands for (a LaunchLoop).
  uint64_t push(const Op& op, uint64_t count = 1);
  // An operation that is run without the log, by the leading thread, while the log is empty: takes the next epoch of the stream.
  uint64_t begin_unlogged(StreamId s) { return any_stream(s).submitted.fetch_add(1, std::memory_order_relaxed) + 1; }
  void end_unlogged(StreamId s, uint64_t epoch) { any_stream(s).completed.store(epoch, std::memory_order_release); }

  // --- streams, with the lock held where the table changes
  bool open_stream(StreamId* out);
  void close_stream(StreamId s);
  Stream* stream(StreamId s) const;  // null: no such stream

  // --- anybody
  uint64_t head() const override { return head_.load(std::memory_order_acquire); }
  uint64_t end() const { return tail_.load(std::memory_order_acquire); }  // of the whole log, host functions and all
  bool empty() const { return head() == end(); }
  bool host_fn_running() const { return host_fn_running_.load(std::memory_order_acquire); }
  bool host_fn_at_head() const { return head() == wall_.load(std::memory_order_acquire); }
  void wait_for_host_fn() const;     // for a moment, or until the one that is running returns

  // --- the leading thread
  uint64_t tail() const override;    // what an executor may look at
  Op& at(uint64_t seq) override { return ring_[seq % kOps]; }
  void retire_to(uint64_t seq, uint64_t fault) override;
  bool failed() const override { return error.code() != GW_OK; }
  void run_host_fn() override;

  StickyError error;

 private:
  void complete(uint64_t seq, uint64_t fault);
  Stream& any_stream(StreamId s) const { return *streams_[s].load(std::memory_order_acquire); }  // also a destroyed one

  static constexpr uint64_t kNoWall = ~uint64_t(0);

  alignas(128) SpinLock lock_;
  std::atomic<uint64_t> tail_{0};
  uint64_t payload_tail_ = 0;        // counts bytes; its position in the ring is the remainder
  void* heap_ = nullptr;             // the payload of the next operation, if it is on the heap
  std::deque<uint64_t> later_walls_; // host functions behind the first one
  std::deque<StreamId> free_streams_;

  alignas(128) std::atomic<uint64_t> head_{0};
  std::atomic<uint64_t> payload_head_{0};
  std::atomic<uint64_t> wall_{kNoWall};  // the first host function in the log
  std::atomic<bool> host_fn_running_{false};
  mutable std::atomic<uint32_t> host_fn_returned_{0};  // futex

  struct Extra { uint64_t payload_end; void* heap; };
  Op* ring_;
  Extra* extra_;
  char* payload_;
  std::atomic<Stream*>* streams_;
  uint32_t num_streams_ = 0;
};

// "kernel saxpy, grid 8 1 1, block 32 1 1", "copy of 100 bytes to 0x1000", ... for error messages
std::string describe(const Op& op);
// "illegal address 0x10" or the text of the trap
std::string describe_fault(uint64_t fault);

}  // namespace gw::rt
