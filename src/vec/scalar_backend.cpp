// Stub. Prototype: makeScalar in scratchpad jit-llvmwfv/src/prep.cpp and launchScalar in jit.cpp.
#include "vec/vec.h"

#include <llvm/IR/Module.h>

namespace gw::vec {
namespace {
class Scalar final : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Scalar; }
  std::vector<jit::Proposal> propose(const KernelInfo&, const analysis::KernelSummary&, const GwLaunch&, std::span<const Range>, uint32_t, uint32_t) const override { return {}; }
  Expected<jit::Emitted> emit(jit::BackendInput, const jit::CompileSpec&) const override { return not_implemented("scalar back end"); }
};
}  // namespace
std::unique_ptr<jit::Backend> make_scalar_backend() { return std::make_unique<Scalar>(); }
}  // namespace gw::vec
