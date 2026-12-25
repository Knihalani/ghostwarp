// summary.h - everything the engine wants to know about a kernel's code without generating any. FROZEN CONTRACT. Module: analysis.
#pragma once
#include <string>
#include <vector>

#include "analysis/footprint.h"
#include "base/kernel_info.h"
#include "base/status.h"

namespace llvm { class Function; }

namespace gw::analysis {

// How threads of one launch can observe each other.
enum class ThreadOrder : uint8_t {
  Free,       // provably not at all, whatever the arguments are (no writes that others read, commuting atomics only)
  ByLaunch,   // depends on the arguments: ConcreteFootprint::order_free decides per launch
  Visible,    // order-dependent atomics, unknown addresses, data flow through memory, or may_spin: keep threads in canonical order where it is cheap,
              // and never re-run or duplicate
};

struct LoopFacts {
  uint32_t depth = 1;                // 1 = outermost
  bool varying_trip = false;         // the exit condition depends on the thread: candidate for warp re-formation
  bool pure = false;                 // no memory access, barrier or warp operation inside
  Expr trips;                        // over launch symbols; Unknown if data dependent
  float body_cost = 0;               // instructions per iteration, nested loops excluded
  float expected_waste = 0;          // 0..1 estimate of lanes idle under masking (from syntactic features; the tuner measures the truth)
};

struct KernelSummary {
  Footprint footprint;
  Expr cost;                         // instructions per thread; Unknown nodes mean "measure it"
  ThreadOrder order = ThreadOrder::Visible;
  std::vector<LoopFacts> loops;      // preorder
  std::vector<uint8_t> rebasable;    // one per slot. 1: the slot is a pointer and its value is used only as the base of accesses listed in the footprint. It
                                     // is never compared, stored, masked, converted for other uses, passed to a call or combined with another root. The
                                     // launch computes the same with a different address that maps the accessed bytes one to one: the condition for keeping
                                     // a dead temporary in scratch memory. When unsure: 0
  std::vector<uint16_t> trip_slots;  // integer slots that a loop exit depends on: launches that agree in them cost about the same
  uint32_t instructions = 0;         // static count in the canonical IR
  uint32_t loads = 0, stores = 0, fp_ops = 0, math_calls = 0;
  bool irreducible = false;
  bool reads_own_writes = false;     // a thread may load bytes it stored earlier (rules out LogBlocks entries)
  bool pointer_from_memory = false;  // some address comes from a loaded value that is not a slot
};

// `f` is in canonical form (jit/canonical.h) and is not modified. Never fails on valid IR: what cannot be analysed is Unknown.
// Deterministic: same IR, same summary. Does not take locks; the caller owns f's context.
KernelSummary summarise(const llvm::Function& f, const KernelInfo& info);

void encode(const KernelSummary& s, std::vector<int64_t>* out);
bool decode(const int64_t** p, const int64_t* end, KernelSummary* out);

}  // namespace gw::analysis
