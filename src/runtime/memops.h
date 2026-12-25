// memops.h - copies and fills on the pool. Private to src/runtime, but planner actions may use it through ops.h.
#pragma once
#include <cstddef>
#include <cstdint>

#include "runtime/pool.h"

namespace gw::rt {

// The leader calls these outside regions. A bad address comes back as a fault.
Fault copy_memory(void* dst, const void* src, size_t bytes);
Fault copy_memory_2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height);
Fault set_memory(void* dst, uint32_t value, uint32_t value_bytes, size_t count);

}  // namespace gw::rt
