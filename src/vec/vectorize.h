// vectorize.h - whole-function vectorisation of a prepared kernel. Private to vec.
#pragma once
#include <string>

#include "vec/combine.h"
#include "vec/plan.h"
#include "vec/shape.h"
#include "vec/suspend.h"
#include "vec/tile.h"

namespace gw::vec {

struct EmitOptions {
  uint32_t contract = 0;          // GW_CONTRACT_REASSOC: floating-point sums over the threads of a tile. GW_CONTRACT_APPROX_MATH: math library
  bool avx512 = true;             // false: the target has AVX2 only
  bool nt = false;                // streaming stores where the launch asks for them
  uint32_t prefetch_bytes = 0;    // software prefetch this far ahead in the direction of the lanes
  bool log = false;               // append stores to global memory to WorkerCtx::log instead of performing them
  bool may_call_runtime = true;   // false for inline entries
  int guard_cost = 24;            // skip code for an empty set of threads if it has more vector instructions than this
  std::optional<CombineOp> combine;  // device atomics go through the cache in kAuxArg
  uint64_t private_offset = 0;    // private arrays start here in the context
  uint32_t* used_contract = nullptr;
};

// Writes the tile function for `f` into the same module. `f` stays as it is. Throws Unsupported.
llvm::Function* vectorize(llvm::Function& f, const TileConfig& config, const SuspendPlan& suspend, ShapeAnalysis& shapes, Plan& plan,
                          const EmitOptions& options, const std::string& name);

}  // namespace gw::vec
