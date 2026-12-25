// reference.h - what a kernel means: every GPU thread is an OS thread, barriers are real barriers, nothing is vectorised. FROZEN CONTRACT.
//
// For small launches in unit tests. Blocks run one after the other, the threads of a block at the same time; so kernels that wait for each other inside a block
// work. Knows the position functions, barriers with their reductions and shared memory; no warp operations. A thread that has returned no longer counts at
// barriers.
#pragma once
#include <span>
#include <string_view>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "support/mini_jit.h"

namespace gwt {
void run_reference(std::string_view ir, const gw::KernelInfo& info, const gw::GwLaunch& launch, std::span<const Symbol> symbols = {});
}  // namespace gwt
