// dirty.h - which pages did the host write since I last looked? Module: osbypass.
//
// The engine sees every write of a kernel or a copy, but not `a[7] = 1` in the host program. The MMU does. Tracked pages are write-protected; the first write to a
// page takes a fault that the kernel resolves by itself (no signal, no thread that serves faults, no privileges) and notes in the page table. That works for
// writes by the kernel too, read(fd, a, n) for example. Linux 6.7 or newer: userfaultfd WP_ASYNC and PAGEMAP_SCAN.
//
// Not seen: writes through another mapping of the same memory, another process that shares it, or a device that pinned the pages before tracking began. Therefore
// only private mappings are accepted.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace gw::os {

struct Span { uintptr_t lo, hi; };

bool dirty_tracking_available();     // asks the kernel once

class DirtyTracker {
 public:
  // Tracks the pages that [p, p + bytes) touches. Null if the kernel cannot do it, or if part of the range is shared memory or not mapped. The first period begins now.
  static std::unique_ptr<DirtyTracker> start(const void* p, size_t bytes);
  ~DirtyTracker();                   // ends tracking and removes the protection
  DirtyTracker(const DirtyTracker&) = delete;
  DirtyTracker& operator=(const DirtyTracker&) = delete;

  // Appends the page ranges written since the previous collect() (or start()), and begins a new period. Reading and clearing is one atomic step per page, so a
  // write that races with the call is reported now or next time, never lost. False: the range was unmapped or replaced meanwhile. Then nothing is known and
  // tracking is over.
  bool collect(std::vector<Span>* written);

  Span range() const { return range_; }

 private:
  DirtyTracker() = default;
  Span range_{};
  bool alive_ = false;
};

}  // namespace gw::os
