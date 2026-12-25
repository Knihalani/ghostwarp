// wfv_backend.cpp - the whole-function vectoriser: which tiles to try.
#include "vec/choose.h"
#include "vec/compile.h"
#include "vec/vec.h"

namespace gw::vec {
namespace {

class Wfv final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Wfv; }

  std::vector<jit::Proposal> propose(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals,
                                     uint32_t entries, uint32_t contract) const override {
    if (info.may_spin || info.uses_recursion) return {};
    jit::CompileSpec base;
    base.backend = jit::BackendId::Wfv;
    base.isa = isa();
    base.fp16 = use_fp16(), base.bf16 = use_bf16();
    base.entries = entries;
    base.contract = contract & jit::kCodeContract;
    return choose_tiles(info, summary, launch, globals, base);
  }

  Expected<jit::Emitted> emit(jit::BackendInput in, const jit::CompileSpec& spec) const override {
    if (in.info->may_spin) return unsupported("threads that wait for each other cannot run in step");
    if (in.info->uses_recursion) return unsupported("recursion");
    const jit::Tile& t = spec.tile;
    auto power_of_two = [](int n) { return n > 0 && (n & (n - 1)) == 0; };
    if (!power_of_two(t.lanes) || t.lanes < 4 || t.lanes > 64 || !power_of_two(t.parts) || !t.rows || t.axis > 2 || t.row_axis > 2) return unsupported("tile shape");
    if (t.rows > 1 && t.axis == t.row_axis) return unsupported("tile shape: rows along the vector axis");
    return compile(std::move(in), spec, false);
  }
};

}  // namespace

std::unique_ptr<jit::Backend> make_wfv_backend() { return std::make_unique<Wfv>(); }

}  // namespace gw::vec
