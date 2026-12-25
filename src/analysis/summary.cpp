// Conservative stub: counts instructions, claims nothing.
#include "analysis/summary.h"

#include <llvm/IR/Function.h>

namespace gw::analysis {
KernelSummary summarise(const llvm::Function& f, const KernelInfo& k) {
  KernelSummary s;
  s.instructions = f.getInstructionCount();
  s.rebasable.assign(k.slots.size(), 0);
  return s;
}
void encode(const KernelSummary&, std::vector<int64_t>*) {}
bool decode(const int64_t**, const int64_t*, KernelSummary*) { return false; }
}  // namespace gw::analysis
