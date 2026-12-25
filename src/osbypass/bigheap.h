// bigheap.h - large host blocks (std::vector, malloc, numpy) on 2 MB pages that stay warm. Module: osbypass. Depends on nothing but the kernel.
//
// glibc hands every large block back to the kernel on free and asks for it again on malloc, so a program pays for 4 KB page faults and for zeroing over and over.
// Here a freed block keeps its pages (marked MADV_FREE: the kernel may take them when memory gets short, and until then nobody pays for them again), new
// memory comes in 2 MB pages, and growing a block moves page tables instead of bytes.
//
// All functions may be called from malloc itself: they never allocate, never throw, keep errno, and survive fork.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace gw::os {

inline constexpr size_t kBigBlock = size_t(4) << 20;    // smaller blocks are not accepted

// Null if bytes < kBigBlock or > the machine's memory, if align > 2 MB, or if the address window is exhausted: use the ordinary heap then. zero: the block reads as zero.
void* big_alloc(size_t bytes, size_t align = 64, bool zero = false) noexcept;
void big_free(void* p) noexcept;                         // p from big_alloc
// Like realloc, for a block of big_alloc and a new size of at least kBigBlock. Null: failed, p is untouched.
void* big_realloc(void* p, size_t bytes) noexcept;
size_t big_size(const void* p) noexcept;                 // usable bytes of the block that starts at p, 0 if there is none

namespace detail {
struct Window { std::atomic<uintptr_t> lo; std::atomic<size_t> bytes; };  // empty until the first big_alloc
extern Window g_big_window;
}
// Does p lie in the window? Two loads and a comparison: this is what free() pays for every small block.
inline bool big_owns(const void* p) noexcept {
  const size_t bytes = detail::g_big_window.bytes.load(std::memory_order_acquire);
  return uintptr_t(p) - detail::g_big_window.lo.load(std::memory_order_relaxed) < bytes;
}

struct BigStats { size_t live, cached; uint64_t allocs, warm_allocs; };   // bytes, and blocks that found all their pages warm
BigStats big_stats() noexcept;
void big_trim() noexcept;                                // gives cached pages back now

// fn(p, bytes, true) is called when a block with pages that do not exist yet is handed out, fn(p, bytes, false) before a block is taken back, both with the whole
// 2 MB pages around the block. prefault_request() and prefault_cancel() fit behind it. It runs inside malloc, so it must not allocate. Null: no calls.
using BigHook = void (*)(void* p, size_t bytes, bool fresh);
void big_set_hook(BigHook fn) noexcept;

// A place whose address modulo 2 MB equals `congruent_to`: page tables can only be shared between equal offsets. Null like big_alloc.
void* big_alloc_at(size_t bytes, uintptr_t congruent_to) noexcept;

}  // namespace gw::os
