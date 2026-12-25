// Stub. Prototype: scratchpad jit-ownir/src/tier0.cpp (known miscompiles: phi parallel copies).
#include "tier0/tier0.h"

#include <llvm/IR/Module.h>

namespace gw::tier0 {
namespace {
class Tier0 final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Tier0; }
  std::vector<jit::Proposal> propose(const KernelInfo&, const analysis::KernelSummary&, const GwLaunch&, std::span<const Range>, uint32_t, uint32_t) const override { return {}; }
  Expected<jit::Emitted> emit(jit::BackendInput, const jit::CompileSpec&) const override { return not_implemented("tier0 back end"); }
};
}  // namespace
std::unique_ptr<jit::Backend> make_tier0_backend() { return std::make_unique<Tier0>(); }
}  // namespace gw::tier0
