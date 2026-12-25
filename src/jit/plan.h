// plan.h - compiled variants and launch plans. FROZEN CONTRACT. Module: jit. No LLVM. Data that the runtime and the planner read without linking jit.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "base/abi.h"
#include "ghostwarp/fastpath.h"
#include "jit/backend.h"

namespace gw::jit {

class Kernel;
struct Race;                         // private to the tuner

// Immutable machine code for one CompileSpec. Lives as long as its Kernel.
struct Variant {
  uint32_t id = 0;                   // unique per kernel, 0 = first compiled
  CompileSpec spec;
  CodeTraits traits;
  GwBlocksFn blocks = nullptr;       // never null
  GwBoxFn box = nullptr;
  gwInlineEntry inlined = nullptr;
  GwThreadsFn threads = nullptr;
  GwLogBlocksFn log_blocks = nullptr;
  uint32_t code_bytes = 0;
  uint32_t entries() const {
    return kBlocks | (box ? kBox : 0) | (inlined ? kInline : 0) | (threads ? kThreads : 0) | (log_blocks ? kLogBlocks : 0);
  }
};
struct SpecialList { std::vector<const Variant*> v; };  // immutable once published; fastest first

// What the engine knows about all launches of similar shape: same kernel, contract, block and dynamic shared memory, and per grid axis the same power of two
// (an extent of 1 is a class of its own). Code, tuning and learned cost live here, so a program whose grid changes with every launch (BFS frontiers, shrinking
// matrices, dynamic batches) compiles and tunes once. A class that has no variant yet borrows one from a class of the same kernel, contract and block.
struct alignas(128) PlanClass {
  Kernel* kernel = nullptr;
  std::atomic<const Variant*> best{nullptr};         // no guards, no grid constants: admissible for every launch of the class. What runs when no special
                                                     // variant is admissible. Null until the first launch has compiled something
  std::atomic<const SpecialList*> special{nullptr};  // variants with guards or grid constants. Tuner::choose tries them first, on every launch
  std::atomic<Race*> race{nullptr};
  // Written after launches, on a separate line.
  alignas(128) std::atomic<uint64_t> launches{0};
  std::atomic<float> ps_per_unit{0};                 // learned picoseconds of one core per unit of KernelSummary::cost; 0 = never measured
  std::atomic<uint32_t> denormal_launches{0};        // launches in which denormals were seen (rt::RegionOptions::fp_flags)
  std::atomic<uint8_t> tuning{0};                    // 0 not started, 1 racing, 2 settled
};

// One (kernel, contract, grid, block, dynamic shared) shape: thin, created by Kernel::plan, address-stable, never destroyed before the kernel. A kernel has at
// most 4096 plans per class; launches with further grids get the class's any-grid plan, whose grid is {0,0,0}. It works like any other except that its
// footprint plan has the grid as a variable and that it is never published to the fast path nor recorded in a LaunchLoop. So: take the grid of a launch
// from GwLaunch, never from the plan.
struct alignas(128) LaunchPlan {
  gwFastPlan fast{};                 // must be first. jit: grid, block, and entry (from Variant::inlined, updated whenever a better one arrives, null as long
                                     // as there is none). runtime: key, id
  Kernel* kernel = nullptr;          // opaque to the runtime
  PlanClass* cls = nullptr;          // never null
  // Copies that keep the runtime and the hot path away from jit::Kernel. Never null, constant, as long-lived as the kernel.
  const KernelInfo* info = nullptr;
  const analysis::KernelSummary* summary = nullptr;
  std::span<const Range> globals;    // storage of info->globals
  std::shared_ptr<const analysis::FootprintPlan> footprint;
  Dim3 grid, block;
  uint32_t dynamic_shared = 0, shared_bytes = 0;
  uint32_t contract = 0;             // & kCodeContract
  uint32_t mxcsr = 0x1F80;           // info->mxcsr(contract): pass it to parallel_for and run_inline
  bool any_grid() const { return grid.x == 0; }
};
static_assert(offsetof(LaunchPlan, fast) == 0);

// Do guards, constant block and constant grid of the variant hold for this launch? Reads slots from launch.params and the variables' storage: call it when the
// launch is about to run, not while planning ahead. fp may be null: then NoAlias and OrderFree do not hold.
bool admissible(const Variant& v, const LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint* fp);

// The variants that one launch may use. Made once per launch by Tuner::choose, before any region is opened, so that worker memory can be reserved for all of
// them; Tuner::pick then only selects inside it. A variant that appears later takes part from the next launch on.
struct Choice {
  static constexpr uint32_t kMax = 8;
  const Variant* v[kMax] = {};       // v[0]: the best known. More than one only while racing
  uint32_t n = 0;
  size_t frame_bytes(uint32_t threads_per_block, uint64_t threads_per_call) const {
    size_t m = 0;
    for (uint32_t i = 0; i < n; i++) m = std::max(m, v[i]->traits.frame_bytes(threads_per_block, threads_per_call));
    return m;
  }
};

// Expected single-core time of a launch: launch_cost() * ps_per_unit. trusted == false: the cost expression is unknown and no launch with the same grid and
// trip_slots was measured, so `ns` is a guess. Such a launch must not run inline: it may be a thousand times heavier than the last one.
struct Estimate { double ns; bool trusted; };
Estimate estimate(const LaunchPlan& p, const GwLaunch& launch);

}  // namespace gw::jit
