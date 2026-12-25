#include "interp/interp.h"

#include "interp/machine.h"
#include "ptx/kernel_view.h"

namespace gw::interp {
namespace {

// Kept per OS thread: the memory is reused from call to call, and nothing is lost when a memory fault leaves run_blocks() by longjmp.
struct State {
  ptx::KernelView view;
  Program program;
  Machine machine;
};

bool needs_shared_memory(const ptx::KernelView& view) {
  if (view.static_shared) return true;
  for (const ptx::Function* f : view.functions) {
    for (const ptx::Inst& inst : f->code) {
      if (inst.op != ptx::Op::Cvta && inst.has(ptx::Mod::Shared)) return true;
    }
  }
  return false;
}

}  // namespace

Expected<uint64_t> run_blocks(const ptx::Source& src, std::string_view kernel, const Resolve& resolve, const GwLaunch& launch, WorkerCtx& ctx,
                              uint64_t block_begin, uint64_t block_end) {
  if (block_begin > block_end || block_end > launch.nblocks) return Error{GW_ERROR_INVALID_VALUE, "blocks out of range"};
  static thread_local State state;
  try {
    state.view = ptx::view_kernel(src.ast(), kernel);
    const size_t shared = std::max<size_t>(launch.shared_bytes, state.view.static_shared);
    if (shared > ctx.shared_cap && (launch.shared_bytes || needs_shared_memory(state.view))) {
      return Error{GW_ERROR_INVALID_VALUE, "the kernel needs " + std::to_string(shared) + " bytes of shared memory, the worker has " +
                                               std::to_string(ctx.shared_cap)};
    }
    decode(state.view, resolve, launch, ctx, &state.program);
    return state.machine.run(state.program, launch, ctx, block_begin, block_end);
  } catch (const ptx::KernelError& e) {
    return Error{e.code, e.what()};
  }
}

}  // namespace gw::interp
