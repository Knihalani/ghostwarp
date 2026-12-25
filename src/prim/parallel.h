// parallel.h - how a primitive runs: one `Run` per call, which leads the pool for the whole call and splits work into blocks.
#pragma once
#include <sched.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

#include "base/cpu.h"
#include "ghostwarp/prim.h"
#include "runtime/pool.h"

namespace gw::prim {

inline constexpr size_t kCacheLine = 64;
inline size_t div_ceil(size_t a, size_t b) { return (a + b - 1) / b; }
template <class T> T* align_up(void* p, size_t alignment = kCacheLine) {
  return reinterpret_cast<T*>((reinterpret_cast<uintptr_t>(p) + alignment - 1) & ~uintptr_t(alignment - 1));
}

// Hands out pieces of Ctx::scratch, each aligned to a cache line. A *_scratch() function adds up scratch_for() of what the primitive takes.
class Scratch {
 public:
  explicit Scratch(const Ctx& c) : next_(static_cast<char*>(c.scratch)), end_(next_ + c.scratch_bytes) {}
  template <class T> T* take(size_t count) {  // null if the caller gave too little
    T* p = align_up<T>(next_);
    if (!next_ || count * sizeof(T) > size_t(end_ - std::min(end_, reinterpret_cast<char*>(p)))) return nullptr;
    next_ = reinterpret_cast<char*>(p + count);
    return p;
  }

 private:
  char *next_, *end_;
};
template <class T> constexpr size_t scratch_for(size_t count) { return count * sizeof(T) + kCacheLine; }

class Run {
 public:
  explicit Run(const Ctx& c) : nested_(rt::in_region()) {
    if (!nested_) lead_.emplace();
    slots_ = nested_ || (c.flags & kSerial) ? 1 : rt::num_slots();
  }
  uint32_t slots() const { return slots_; }
  // For arrays with one element per slot that takes part. Inside a region that is one slot with any number.
  size_t index_of(uint32_t slot) const { return slots_ == 1 ? 0 : slot; }

  // f(block, slot) for every block, in any order. ns_per_block decides whether waking other slots pays.
  template <class F> void blocks(size_t count, double ns_per_block, F&& f) { run(count, ns_per_block, false, f); }
  // Blocks start in ascending order, so that a block may wait for earlier ones.
  template <class F> void ascending_blocks(size_t count, double ns_per_block, F&& f) { run(count, ns_per_block, true, f); }

  // GW_OK, or the error of the first region that hit unmapped memory. Later regions are skipped.
  gwResult result() const { return rt::fault_code(fault_); }

 private:
  static constexpr size_t kMaxChunks = 65535;  // of the pool

  template <class F> void run(size_t count, double ns_per_block, bool ascending, F& f) {
    if (count == 0 || fault_ != rt::kNoFault) return;
    struct Job { F* f; size_t count, blocks_per_chunk; } job{&f, count, div_ceil(count, kMaxChunks)};
    const auto body = [](void* p, uint32_t begin, uint32_t end, uint32_t slot) {
      const Job& j = *static_cast<Job*>(p);
      const size_t last = std::min(j.count, size_t(end) * j.blocks_per_chunk);
      for (size_t b = size_t(begin) * j.blocks_per_chunk; b < last; b++) (*j.f)(b, slot);
    };
    const uint32_t chunks = uint32_t(div_ceil(count, job.blocks_per_chunk));
    rt::RegionOptions options;
    options.ascending = ascending;
    const bool alone = slots_ == 1 || chunks == 1 || double(count) * ns_per_block < rt::parallel_threshold_ns();
    if (nested_) body(&job, 0, chunks, rt::current_slot());
    else fault_ = alone ? rt::run_inline(chunks, body, &job, options) : rt::parallel_for(chunks, 1, body, &job, options);
  }

  bool nested_;
  uint32_t slots_ = 1;
  rt::Fault fault_ = rt::kNoFault;
  std::optional<rt::Lead> lead_;
};

// Passes a value from block to block: block b waits for the value of b - 1 and hands its own to b + 1. Use with ascending_blocks().
template <class T> struct Chain {
  struct alignas(kCacheLine) Link { std::atomic<uint32_t> ready; T value; };
  Link* links;

  static size_t scratch_bytes(size_t blocks) { return scratch_for<Link>(blocks + 1); }
  bool init(Scratch& s, size_t blocks, T first) {
    links = s.take<Link>(blocks + 1);
    if (!links) return false;
    for (size_t b = 0; b <= blocks; b++) links[b].ready.store(0, std::memory_order_relaxed);
    links[0].value = first;
    links[0].ready.store(1, std::memory_order_release);
    return true;
  }
  T wait(size_t block) const {
    for (uint32_t spins = 0; !links[block].ready.load(std::memory_order_acquire); spins++) {
      if (spins < 4096) __builtin_ia32_pause();
      else sched_yield();                      // the predecessor may have lost its CPU
    }
    return links[block].value;
  }
  void publish(size_t block, T value) const {  // the value for `block`
    links[block].value = value;
    links[block].ready.store(1, std::memory_order_release);
  }
  T last(size_t blocks) const { return links[blocks].value; }
};

// Outputs from this size on are written past the caches.
inline constexpr size_t kStreamBytes = size_t(16) << 20;
inline bool use_streaming(const Ctx& c, const void* out, size_t bytes) {
  return bytes >= kStreamBytes && !(c.flags & kNoStreaming) && reinterpret_cast<uintptr_t>(out) % kCacheLine == 0;
}

}  // namespace gw::prim
