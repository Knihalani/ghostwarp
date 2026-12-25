// trace_internal.h - private to src/runtime.
#pragma once
#include <cstdint>

namespace gw::rt {

void forget_reports(uint32_t stream);  // the number of the stream is about to be used for another one

}  // namespace gw::rt
