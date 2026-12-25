// Stub. Prototype: scratchpad moonshot-lifting/{src,lib} (attic is superseded).
#include "lift/lift.h"

namespace gw::lift {
namespace {
class LiftPass final : public planner::Pass {
 public:
  const char* name() const override { return "lift"; }
  int order() const override { return planner::kOrderLift; }
  uint32_t contracts() const override { return GW_CONTRACT_REASSOC | GW_CONTRACT_FP32_FAITHFUL | GW_CONTRACT_BF16 | GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC | GW_CONTRACT_TOLERANCE; }
  bool run(planner::PendingGraph&) override { return false; }
};
}  // namespace
std::unique_ptr<planner::Pass> make_lift_pass() { return std::make_unique<LiftPass>(); }
Expected<LiftPlan> lift(const llvm::Function&, const KernelInfo&, const GwLaunch&, std::span<const Range>, uint32_t) { return not_implemented("lift::lift"); }
bool bindable(const LiftPlan&, const uint64_t*) { return false; }
}  // namespace gw::lift
