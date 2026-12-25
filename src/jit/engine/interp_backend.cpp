// interp_backend.cpp - the interpreter in the shape of a back end, so that the last fallback is an ordinary variant.
#include <llvm/IR/Module.h>

#include "interp/interp.h"
#include "jit/engine/impl.h"
#include "vec/choose.h"

namespace gw::jit {

namespace {

// Returns the error instead of raising it, so that everything with a destructor is gone before gw_rt_trap unwinds. The text goes to the log.
gwResult interpret(const GwLaunch& launch, WorkerCtx& ctx, uint64_t begin, uint64_t end) {
  const auto* plan = static_cast<const LaunchPlan*>(launch.plan);
  Program::Impl& program = *Kernel::Impl::of(*plan->kernel).program;
  const interp::Resolve resolve = [&](std::string_view name) -> void* {
    Expected<Program::Global> g = program.self->global(name);
    return g.ok() ? g->address : nullptr;
  };
  Expected<uint64_t> done = interp::run_blocks(*program.front->source(), plan->info->name, resolve, launch, ctx, begin, end);
  if (done.ok()) return GW_OK;
  log(1, "%s: interpreter: %s", plan->info->name.c_str(), done.error().detail.c_str());
  return done.code();
}
void blocks_entry(const GwLaunch* launch, WorkerCtx* ctx, uint64_t begin, uint64_t end) {
  if (const gwResult r = interpret(*launch, *ctx, begin, end); r != GW_OK) gw_rt_trap(launch, ctx, uint32_t(r), begin * launch->threads_per_block);
}

class InterpBackend final : public Backend {
 public:
  BackendId id() const override { return BackendId::Interp; }
  std::vector<Proposal> propose(const KernelInfo& info, const analysis::KernelSummary& s, const GwLaunch& launch, std::span<const Range> globals,
                                uint32_t entries, uint32_t) const override {
    if (entries & ~uint32_t(kBlocks | kBox | kInline)) return {};
    Proposal p;
    p.spec.backend = BackendId::Interp;
    // Counted with the trips of the loops, as the other back ends do: without them a kernel with a long loop looks cheap here and never leaves the interpreter.
    p.cost = 100.0 * vec::instructions_per_thread(info, s, launch, globals);
    p.compile_us = 1;
    return {p};
  }
  Expected<Emitted> emit(BackendInput, const CompileSpec&) const override {
    Emitted e;
    e.native.blocks = reinterpret_cast<void*>(blocks_entry);
    e.traits.notes = "interpreter";
    return e;
  }
};

}  // namespace

std::unique_ptr<Backend> make_interp_backend() { return std::make_unique<InterpBackend>(); }

}  // namespace gw::jit
