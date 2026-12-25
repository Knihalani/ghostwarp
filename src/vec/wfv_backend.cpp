// Stub. Prototype: scratchpad jit-llvmwfv/src with the fixes of judge2/wfvfix/wfv.cpp.
#include "vec/vec.h"

#include <llvm/IR/Module.h>

namespace gw::vec {
namespace {
class Wfv final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Wfv; }
  std::vector<jit::Proposal> propose(const KernelInfo&, const analysis::KernelSummary&, const GwLaunch&, std::span<const Range>, uint32_t, uint32_t) const override { return {}; }
  Expected<jit::Emitted> emit(jit::BackendInput, const jit::CompileSpec&) const override { return not_implemented("wfv back end"); }
};
}  // namespace
std::unique_ptr<jit::Backend> make_wfv_backend() { return std::make_unique<Wfv>(); }
}  // namespace gw::vec
