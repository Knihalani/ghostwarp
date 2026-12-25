// profile.h - per-kernel totals for GW_PROFILE=1, printed as a table when the program ends. Module: runtime. For executors, next to report_launch(), which does not
// know the kernel.
#pragma once
#include <cstdint>
#include <string_view>

namespace gw::rt {

// threads_skipped: as in gwLaunchReport. No effect without GW_PROFILE=1.
void profile_launch(std::string_view kernel, uint64_t exec_ns, uint64_t threads, uint64_t threads_skipped);

// A copy of `name` that lives until the process ends, the same pointer for equal names. For trace_span(), whose names must outlive the kernel.
const char* permanent_name(std::string_view name);

}  // namespace gw::rt
