// host_paths.h - functions that run one lane at a time in host code: the GWM_HOST_PATH functions of device/.
#pragma once
#include <cstdint>
#include <span>

#include "mathlib/mathlib.h"

namespace gw::mathlib {

// Calling convention of the lane loops that widened code calls: `data` holds each argument as 16 lanes in slots of 8 bytes, one argument after the other. The result
// replaces the first argument. Only lanes whose bit in `mask` is set are read and written.
inline constexpr uint32_t kHostLanes = 16, kHostSlotBytes = 8;
using HostLoop = void (*)(void* data, uint64_t mask);

// Named "gwhost_<function>".
std::span<const Symbol> host_loops();

}  // namespace gw::mathlib
