// interp.h - the engine's own PTX interpreter: exact, slow, complete. FROZEN CONTRACT. Module: ptx.
//
// Role: the last fallback when every back end refuses a kernel, and the reference for GW_CHECK. It works on the AST, not on LLVM IR, so
// it also covers lowering bugs. It must implement every construct that Source::parse accepts and lower() supports.
// It is NOT the oracle of the test-suite: that one (tests/oracle) shares no code with the engine.
#pragma once
#include <functional>
#include <string_view>

#include "base/abi.h"
#include "base/status.h"
#include "ptx/frontend.h"

namespace gw::interp {

// Address of a module variable's storage.
using Resolve = std::function<void*(std::string_view name)>;

// Runs blocks [begin, end) of a launch on the calling thread, one block after the other, threads of a block interleaved only at barriers and warp
// operations, and after a bounded number of iterations of a loop, so that threads may wait for each other (may_spin). Uses ctx->shared; private memory
// is its own. Runs under the caller's MXCSR. Memory faults propagate as signals, like generated code.
// Errors: GW_ERROR_NOT_SUPPORTED, GW_ERROR_LAUNCH_FAILURE (all threads stuck), GW_ERROR_ASSERT.
// Thread-safe: `src` is immutable, every call has its own state.
Expected<uint64_t> run_blocks(const ptx::Source& src, std::string_view kernel, const Resolve& resolve, const GwLaunch& launch, WorkerCtx& ctx,
                              uint64_t block_begin, uint64_t block_end);  // value: instructions executed

}  // namespace gw::interp
