// memory_kinds.h - what kind of memory a pointer belongs to. The engine knows allocations but does not tell how they were made, so the libraries of this
// module remember those that are not plain device memory. libcudart and libcuda each remember their own.
#pragma once
#include <atomic>
#include <mutex>
#include <unordered_map>

#include "ghostwarp/ghostwarp.h"

namespace gw::cuda {

enum class Memory { Pageable, Pinned, Device, Managed };

class MemoryKinds {
 public:
  struct Block { Memory kind; unsigned flags; };

  static MemoryKinds& get() {
    static MemoryKinds* const m = new MemoryKinds;  // never destroyed: used from atexit handlers
    return *m;
  }
  void add(const void* p, Memory kind, unsigned flags) {
    std::lock_guard lock(mutex_);
    blocks_[p] = {kind, flags};
    count_.store(blocks_.size(), std::memory_order_relaxed);
  }
  void remove(const void* p) {
    if (!count_.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(mutex_);
    blocks_.erase(p);
    count_.store(blocks_.size(), std::memory_order_relaxed);
  }
  // p may point into the middle of an allocation. Memory that ghostwarp does not know is pageable host memory.
  Block of(const void* p) {
    void* base;
    size_t bytes;
    if (gwMemGetRange(p, &base, &bytes) != GW_OK) return {Memory::Pageable, 0};
    if (count_.load(std::memory_order_relaxed)) {
      std::lock_guard lock(mutex_);
      if (const auto it = blocks_.find(base); it != blocks_.end()) return it->second;
    }
    return {Memory::Device, 0};
  }

 private:
  std::mutex mutex_;
  std::unordered_map<const void*, Block> blocks_;  // by base address
  std::atomic<size_t> count_{0};                   // lets programs without such memory avoid the lock
};

}  // namespace gw::cuda
