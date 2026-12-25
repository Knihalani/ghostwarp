#include "runtime/ring_log.h"

#include <sys/mman.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <utility>

#include "base/cpu.h"
#include "base/env.h"
#include "runtime/engine_code.h"
#include "runtime/futex.h"
#include "runtime/pool_internal.h"
#include "runtime/trace.h"

namespace gw::rt {
namespace {

// Zeroed memory that takes up space only where it is used.
template <class T> T* map_array(size_t n) {
  void* p = mmap(nullptr, n * sizeof(T), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  GW_CHECK_INTERNAL(p != MAP_FAILED);
  return static_cast<T*>(p);
}

constexpr size_t payload_size(size_t bytes) { return (bytes + 63) / 64 * 64 + 64; }  // 64 readable bytes behind it

}  // namespace

// ---- errors ----------------------------------------------------------------------------------------------------------------

void StickyError::raise(gwResult code, std::string detail) {
  std::lock_guard lock(mu_);
  if (code_.load(std::memory_order_relaxed) != GW_OK) return;  // the first one counts
  detail_ = std::move(detail);
  log(2, "error %d: %s", int(code), detail_.c_str());
  code_.store(code, std::memory_order_release);
}
gwResult StickyError::report() {
  const gwResult c = code();
  if (c == GW_OK) return c;
  std::lock_guard lock(mu_);
  reported_.store(true, std::memory_order_relaxed);
  set_error_detail(detail_);
  return c;
}
void StickyError::clear() {
  std::lock_guard lock(mu_);
  reported_.store(false, std::memory_order_relaxed);
  code_.store(GW_OK, std::memory_order_release);
  detail_.clear();
}

std::string describe(const Op& op) {
  char text[128];
  switch (op.kind) {
    case OpKind::Launch: {
      const GwLaunch& l = op.launch.launch;
      std::snprintf(text, sizeof text, ", grid %u %u %u, block %u %u %u", l.grid[0], l.grid[1], l.grid[2], l.block[0], l.block[1], l.block[2]);
      return "kernel " + op.launch.plan->info->name + text;
    }
    case OpKind::LaunchLoop:
      return "a repeated sequence of launches that begins with kernel " + op.loop->body[0].plan->info->name;
    case OpKind::Native: return "native operation";
    case OpKind::Copy:
    case OpKind::Copy2D:
      std::snprintf(text, sizeof text, "copy of %zu bytes from %p to %p", op.copy.bytes * std::max<size_t>(op.copy.height, 1), op.copy.src, op.copy.dst);
      return text;
    case OpKind::Set:
      std::snprintf(text, sizeof text, "fill of %zu bytes at %p", op.set.count * op.set.value_bytes, op.set.dst);
      return text;
    default: return "operation";
  }
}

std::string describe_fault(uint64_t fault) {
  char text[256];
  take_trap_text(text, sizeof text);  // in any case, or an old one would turn up later
  if (fault & 1) {
    std::snprintf(text, sizeof text, "illegal address %#llx", (unsigned long long)(fault & ~uint64_t(1)));
    return text;
  }
  return text[0] ? text : gwErrorString(fault_code(fault));
}

// ---- submission --------------------------------------------------------------------------------------------------------------

RingLog::RingLog()
    : ring_(map_array<Op>(kOps)), extra_(map_array<Extra>(kOps)), payload_(map_array<char>(kPayload)), streams_(map_array<std::atomic<Stream*>>(kMaxStreams)) {
  StreamId default_stream;
  open_stream(&default_stream);
}

bool RingLog::has_room(size_t payload) const {
  const uint64_t head = this->head();
  if (tail_.load(std::memory_order_relaxed) - head >= kOps) return false;
  if (!payload || payload > kLargestPayload) return true;
  // The worst case includes the end of the ring that is left over when the payload does not fit there.
  return payload_tail_ + 2 * payload_size(payload) <= payload_head_.load(std::memory_order_acquire) + kPayload || head == tail_.load(std::memory_order_relaxed);
}

char* RingLog::payload(size_t bytes) {
  if (bytes > kLargestPayload) {
    heap_ = std::aligned_alloc(64, payload_size(bytes));
    GW_CHECK_INTERNAL(heap_);
    return static_cast<char*>(heap_);
  }
  if (empty()) {  // start again at the beginning, which is still in the cache
    payload_tail_ = 0;
    payload_head_.store(0, std::memory_order_relaxed);
  }
  const size_t size = payload_size(bytes);
  if (payload_tail_ % kPayload + size > kPayload) payload_tail_ = (payload_tail_ / kPayload + 1) * kPayload;
  char* p = payload_ + payload_tail_ % kPayload;
  payload_tail_ += size;
  return p;
}

uint64_t RingLog::push(const Op& source, uint64_t count) {
  const uint64_t seq = tail_.load(std::memory_order_relaxed);
  Stream& s = any_stream(source.stream);
  Op& op = *new (&ring_[seq % kOps]) Op(source);
  op.seq = seq;
  op.epoch = s.submitted.fetch_add(count, std::memory_order_relaxed) + count;
  op.submit_ns = config().profile || tracing() ? now_ns() : 0;
  s.end = seq + 1;
  extra_[seq % kOps] = {payload_tail_, heap_};
  heap_ = nullptr;
  if (op.kind == OpKind::HostFn) {
    // The wall must stand before the operation can be seen. The leader takes walls down under this lock.
    if (wall_.load(std::memory_order_relaxed) == kNoWall) wall_.store(seq, std::memory_order_release);
    else later_walls_.push_back(seq);
  }
  tail_.store(seq + 1, std::memory_order_seq_cst);
  return seq;
}

// ---- streams -----------------------------------------------------------------------------------------------------------------

Stream* RingLog::stream(StreamId s) const {
  Stream* p = s < kMaxStreams ? streams_[s].load(std::memory_order_acquire) : nullptr;
  return p && p->open ? p : nullptr;
}

bool RingLog::open_stream(StreamId* out) {
  // Numbers of destroyed streams are used again once their last operation has completed.
  if (!free_streams_.empty() && any_stream(free_streams_.front()).end <= head()) {
    *out = free_streams_.front();
    free_streams_.pop_front();
    Stream& s = any_stream(*out);
    s.submitted.store(0, std::memory_order_relaxed);
    s.completed.store(0, std::memory_order_relaxed);
    s.end = 0;
    s.open = true;
    return true;
  }
  if (num_streams_ == kMaxStreams) return false;
  *out = num_streams_++;
  streams_[*out].store(new Stream, std::memory_order_release);
  return true;
}
void RingLog::close_stream(StreamId s) {
  any_stream(s).open = false;
  free_streams_.push_back(s);
}

// ---- execution ---------------------------------------------------------------------------------------------------------------

uint64_t RingLog::tail() const {
  const uint64_t t = end();          // first: a host function in front of t is then visible in wall_
  return std::min(t, wall_.load(std::memory_order_acquire));
}

void RingLog::retire_to(uint64_t seq, uint64_t fault) {
  GW_CHECK_INTERNAL(seq >= head_.load(std::memory_order_relaxed) && seq <= tail());
  complete(seq, fault);
}

void RingLog::complete(uint64_t seq, uint64_t fault) {
  const uint64_t head = head_.load(std::memory_order_relaxed);
  if (fault) {
    const std::string what = seq > head ? describe(at(seq - 1)) : "operation";
    error.raise(fault_code(fault), what + ": " + describe_fault(fault));
  }
  if (seq == head) return;
  uint64_t now = 0;
  for (uint64_t i = head; i < seq; i++) {
    Op& op = at(i);
    if (op.kind == OpKind::EventRecord) {
      if (!now) now = now_ns();
      op.event.event->complete(op.event.generation, now);
      op.event.event->release();
    } else if (op.kind == OpKind::LaunchLoop) {
      delete op.loop;
    }
    if (void* heap = std::exchange(extra_[i % kOps].heap, nullptr)) std::free(heap);
    any_stream(op.stream).completed.store(op.epoch, std::memory_order_release);
  }
  payload_head_.store(extra_[(seq - 1) % kOps].payload_end, std::memory_order_release);
  head_.store(seq, std::memory_order_seq_cst);
}

void RingLog::run_host_fn() {
  const Op& op = at(head());
  GW_CHECK_INTERNAL(host_fn_at_head() && !host_fn_running());
  host_fn_running_.store(true, std::memory_order_relaxed);  // under the lead, so everybody who leads after us sees it
  const uint32_t depth = suspend_lead();
  {
    const EngineCode scope;
    op.host.fn(op.host.user);
  }
  resume_lead(depth);
  {
    std::lock_guard guard(lock_);
    uint64_t next = kNoWall;
    if (!later_walls_.empty()) {
      next = later_walls_.front();
      later_walls_.pop_front();
    }
    wall_.store(next, std::memory_order_release);
  }
  complete(head() + 1, kNoFault);
  host_fn_running_.store(false, std::memory_order_release);
  host_fn_returned_.fetch_add(1, std::memory_order_release);
  futex_wake(&host_fn_returned_);
}

void RingLog::wait_for_host_fn() const {
  const uint32_t before = host_fn_returned_.load(std::memory_order_acquire);
  for (int i = 0; i < 2000; i++) {
    if (!host_fn_at_head()) return;
    if (i < 200) _mm_pause();
    else sched_yield();
  }
  if (host_fn_at_head()) futex_wait(&host_fn_returned_, before, 1'000'000);
}

}  // namespace gw::rt
