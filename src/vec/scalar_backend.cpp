// scalar_backend.cpp - one thread at a time: the back end that takes every kernel, and the yardstick for the others.
#include "vec/compile.h"
#include "vec/vec.h"

namespace gw::vec {
namespace {

class Scalar final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Scalar; }

  std::vector<jit::Proposal> propose(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range>,
                                     uint32_t entries, uint32_t contract) const override {
    jit::Proposal p;
    p.spec.backend = jit::BackendId::Scalar;
    p.spec.isa = isa();
    p.spec.entries = entries;
    p.spec.contract = contract & jit::kCodeContract;
    p.spec.tile = {.lanes = 1, .parts = 1, .rows = 1, .axis = 0, .row_axis = 1, .whole_block = false};
    // Kernels that wait keep a context per thread, whose place depends on the size of the block.
    if (!info.free_iteration_space()) p.spec.block = {launch.block[0], launch.block[1], launch.block[2]};
    p.spec.effort = 1;
    const double instructions = std::max(8u, summary.instructions);
    p.cost = 0.4 * instructions;  // about 0.8 cycles each; loops make both this and the other back ends' estimates too small
    p.compile_us = 2000 + 25 * instructions;
    return {p};
  }

  Expected<jit::Emitted> emit(jit::BackendInput in, const jit::CompileSpec& spec) const override { return compile(std::move(in), spec, true); }
};

}  // namespace

std::unique_ptr<jit::Backend> make_scalar_backend() { return std::make_unique<Scalar>(); }

}  // namespace gw::vec
