// bulk.h - parallel copies and fills. Private to the planner.
//
// Faults are contained like those of kernels: a copy from a wild pointer ends in a sticky error, not in a dead process. Called by the leading thread,
// outside regions. The ledger is the caller's business.
#pragma once
#include <cstddef>
#include <cstdint>

#include "runtime/pool.h"

namespace gw::planner {

// Like memmove. Uses streaming stores for blocks that would only wash through the caches.
rt::Fault bulk_copy(void* dst, const void* src, size_t bytes);
rt::Fault bulk_copy2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height);
// `count` elements of value_bytes (1, 2 or 4) bytes, each set to the low bytes of value.
rt::Fault bulk_set(void* dst, uint32_t value, uint32_t value_bytes, size_t count);

// From this many bytes on, written once, streaming stores beat ordinary ones: twice the L2 of all slots.
size_t streaming_threshold();

}  // namespace gw::planner
