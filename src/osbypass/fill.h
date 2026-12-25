// fill.h - filling large arrays, for one thread or for one part of a fill on many. Module: osbypass. Depends on nothing, so malloc may use it.
//
// memset does not know how many cores fill at the same time, and glibc's keeps reading the destination into the cache up to a size of hundreds of MB. The caller
// knows better: ask fill_streams() once for the whole operation. Copies have no counterpart here, because nothing was faster than the runtime's own.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::os {

// Should `bytes` in total, split over `threads` cores in equal parts, bypass the caches?
bool fill_streams(size_t bytes, unsigned threads) noexcept;

// Writes the 4 bytes of `pattern` over and over, starting with its lowest byte at dst. Any alignment, any length. No locks, no allocation: a fault may unwind out of
// it. Streaming stores are followed by a fence, so the bytes are visible like ordinary ones.
void fill(void* dst, uint32_t pattern, size_t bytes, bool stream) noexcept;

}  // namespace gw::os
