// Stub: proposes nothing. docs/research/warp-reform.md describes the prototype.
#include "reform/reform.h"

#include <llvm/IR/Module.h>

namespace gw::reform {
namespace {
class Reform final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Reform; }
  std::vector<jit::Proposal> propose(const KernelInfo&, const analysis::KernelSummary&, const GwLaunch&, std::span<const Range>, uint32_t, uint32_t) const override { return {}; }
  Expected<jit::Emitted> emit(jit::BackendInput, const jit::CompileSpec&) const override { return not_implemented("reform back end"); }
};
}  // namespace
std::unique_ptr<jit::Backend> make_reform_backend() { return std::make_unique<Reform>(); }
}  // namespace gw::reform
