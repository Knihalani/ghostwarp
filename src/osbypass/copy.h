// copy.h - copies and fills for one thread, by route. Module: osbypass. Depends on nothing, so malloc may use it.
//
// memcpy does not know how many cores copy at the same time and guesses the route from the size of one call. The caller knows better: ask route_for() once for
// the whole operation, then hand every piece to copy(). Any alignment, no overlap. No locks, no allocation: a fault may unwind out of all of these.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {

enum class Route : uint8_t {
  Cached,                            // ordinary stores: everything fits into the L2 caches of the cores at work
  Stream,                            // streaming stores: the destination is not read first and ends up in memory. Source prefetched from L3
  Far,                               // the same with four pages side by side: neither side is in any cache
};
// For an operation of `bytes` in total, split over `threads` cores in equal parts.
Route copy_route(size_t bytes, unsigned threads) noexcept;
Route fill_route(size_t bytes, unsigned threads) noexcept;

// Streaming routes end with a fence, so the bytes are visible like ordinary stores.
void copy(Route route, void* dst, const void* src, size_t bytes) noexcept;
// Writes the 4 bytes of `pattern` over and over, starting with its lowest byte at dst.
void fill(Route route, void* dst, uint32_t pattern, size_t bytes) noexcept;

// Straightforward versions, for tests.
void copy_reference(void* dst, const void* src, size_t bytes) noexcept;
void fill_reference(void* dst, uint32_t pattern, size_t bytes) noexcept;

}  // namespace gw::os
