// prefault.h - idle threads take the page faults of memory that will be written soon. Module: osbypass.
//
// The first write to a 2 MB page costs about 0.3 ms: the kernel finds a page and zeroes it. A program that allocates, prepares data on one thread and only then
// starts computing leaves the other cores idle just when these faults could be taken care of. The arena announces fresh memory; workers call
// prefault_step() while they have nothing to do. It never changes contents, so it may race with anything, including the release of the memory.
//
// A program that fills and copies three arrays of 256 MB on one thread took 443 ms with glibc, 398 with libgwhost, 273 with one idle thread and 233 with three.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {

// A hint. Whole 2 MB pages inside [p, p + bytes), anonymous memory. Only as much is taken as the machine and the memory cgroup have to spare: a quarter of what is
// available at this moment, because a program may allocate far more than it uses.
void prefault_request(void* p, size_t bytes) noexcept;
// Forget announced memory that is about to be freed. A step that is running may still finish.
void prefault_cancel(void* p, size_t bytes) noexcept;
// Whoever has idle threads says so here; until then, and after null, requests are ignored. wake() is called after every request on the thread that made it,
// possibly inside malloc: idle threads may be asleep.
void prefault_set_wake(void (*wake)()) noexcept;
bool prefault_pending() noexcept;                       // one load
// Announces fresh blocks of the program's own malloc too, if libgwhost.so is part of the program. False if it is not.
bool prefault_host_heap() noexcept;
// Populates one page of 2 MB, about 0.3 ms. False: nothing to do (one load). Any thread; holds no lock meanwhile.
bool prefault_step() noexcept;

uint64_t prefault_pages() noexcept;                     // done so far
// Bytes that can be allocated now without pushing the machine or the cgroup into reclaim.
size_t spare_memory() noexcept;

}  // namespace gw::os
