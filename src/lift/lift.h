// lift.h - recognising algorithms in kernels and calling better ones. FROZEN CONTRACT. Module: analysis.
//
// Pass "lift": kernel IR + concrete scalars + shape -> symbolic memory effects -> match against known algorithms (GEMM and relatives,
// convolution, reductions, histograms, transposes, moving sums, DFT, n-body, sorting networks across a sequence) -> dense.h / prim.h call bound to the
// real pointers. Exact by default: a match that changes a bit needs the matching contract bit. Rejected and accepted plans are cached by signature.
#pragma once
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "analysis/footprint.h"
#include "base/status.h"
#include "planner/pass.h"

namespace llvm { class Function; }

namespace gw::lift {

std::unique_ptr<planner::Pass> make_lift_pass();

// The recogniser without the planner, for tests and tools (gwrun --explain).
struct LiftPlan {
  std::string kind;                  // "gemm", "conv2d", "histogram", ...
  std::string detail;                // human-readable parameters
  uint32_t used_contract = 0;
  double est_ns = 0;
  // Byte ranges relative to pointer slots: the plan is valid for other pointers if written ranges are disjoint from all others.
  struct Span { uint32_t slot; int64_t lo, hi; bool write; };
  std::vector<Span> spans;
  std::function<rt::Fault(const uint64_t* slots)> run;  // uses parallel_for; pointer-independent, takes the pointers from the slot values
};
// GW_ERROR_NOT_SUPPORTED with the reason if nothing matches.
Expected<LiftPlan> lift(const llvm::Function& canonical, const KernelInfo& info, const GwLaunch& launch, std::span<const Range> globals, uint32_t contract);
bool bindable(const LiftPlan& p, const uint64_t* slots);

}  // namespace gw::lift
