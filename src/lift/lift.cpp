// The recogniser: kernel IR + launch -> plan. See lift.h, and evaluate.h for the way through.
#include "lift/lift.h"

#include <llvm/IR/Function.h>
#include <llvm/IR/Module.h>

#include "lift/evaluate.h"
#include "lift/lift_with_slots.h"
#include "lift/patterns.h"

namespace gw::lift {
namespace {

// LiftPlan::Span can say "these bytes, relative to the pointer". A pointer slot that held no address when the launch was lifted (null, usually) was a plain number to the
// evaluator, so the plan only holds while it has that value: such spans have hi == kPinned, and lo is the value.
constexpr int64_t kPinned = INT64_MIN;

bool is_address(uint64_t p) { return p >= kLowestAddress && p < kHighestAddress; }

LiftedPlan to_lifted(Plan plan, const KernelInfo& info, const uint64_t* slots) {
  LiftedPlan r;
  r.repeatable = plan.repeatable;
  r.kind = std::move(plan.kind);
  r.detail = std::move(plan.detail);
  r.used_contract = plan.used_contract;
  r.est_ns = plan.est_ns;
  for (const Access& a : plan.accesses) r.spans.push_back({uint32_t(a.slot), a.lo, a.hi, a.write});
  for (size_t i = 0; i < info.slots.size(); i++) {
    if (info.slots[i].kind != ParamKind::Pointer) continue;
    if (is_address(slots[i])) r.spans.push_back({uint32_t(i), 0, 0, false});
    else r.spans.push_back({uint32_t(i), int64_t(slots[i]), kPinned, false});
  }
  r.run = [run = std::move(plan.run)](const uint64_t* s) { return run(Pointers{s}); };
  return r;
}

}  // namespace

Expected<LiftPlan> lift(const llvm::Function& canonical, const KernelInfo& info, const GwLaunch& launch, std::span<const Range> globals, uint32_t contract) {
  if (globals.size() < info.globals.size()) return Error{GW_ERROR_INVALID_VALUE, "lift: storage of a module variable is missing"};
  std::vector<uint64_t> slots(info.slots.size() + 1);
  load_slots(info, launch.params, globals, slots.data());
  Reading r = read_launch(canonical, info, launch, slots.data(), contract);
  if (!r.plan) return unsupported(r.why);
  return LiftPlan(std::move(*r.plan));
}

Reading read_launch(const llvm::Function& canonical, const KernelInfo& info, const GwLaunch& launch, const uint64_t* slots, uint32_t contract) {
  Reading r;
  const std::unique_ptr<llvm::Module> copy = prepare(canonical);
  llvm::Function* kernel = nullptr;
  if (copy)
    for (llvm::Function& f : *copy)
      if (!f.isDeclaration()) kernel = &f;
  if (info.host_visible_effects) r.why = "the kernel prints, allocates or asserts";
  else if (info.uses_recursion) r.why = "the kernel is recursive";
  else if (!copy) r.why = "the kernel cannot be copied";
  else if (!kernel) r.why = "the kernel has no body";
  if (!r.why.empty()) return r;

  const Summary summary = evaluate(*kernel, info, launch, slots);
  if (!summary.ok) {
    r.why = summary.why.empty() ? "the kernel is too complex" : summary.why;
    return r;
  }
  const Activate activate(summary.ctx.get());
  try {
    r.plan = to_lifted(match(summary, {contract, info.mxcsr(contract)}), info, slots);
    return r;
  } catch (const Refusal& e) {
    r.why = e.what();
  }
  r.step = sort_step(summary);
  return r;
}

bool bindable(const LiftPlan& p, const uint64_t* slots) {
  if (!p.run) return false;
  for (const LiftPlan::Span& a : p.spans) {
    const uint64_t at = slots[a.slot];
    if (a.hi == kPinned) {
      if (at != uint64_t(a.lo)) return false;
      continue;
    }
    if (!is_address(at)) return false;
    if (a.lo == a.hi) continue;
    if (int64_t(at) + a.lo < int64_t(kLowestAddress) || int64_t(at) + a.hi > int64_t(kHighestAddress)) return false;
  }
  for (const LiftPlan::Span& a : p.spans) {
    if (!a.write || a.hi <= a.lo) continue;
    for (const LiftPlan::Span& b : p.spans) {
      if (&a == &b || b.hi <= b.lo) continue;
      // Relative to one pointer the memory proof has shown which cells meet: overlaps of ranges mean nothing there. Overlaps between slots are new.
      if (a.slot == b.slot) continue;
      const int64_t x = int64_t(slots[a.slot]), y = int64_t(slots[b.slot]);
      if (x + a.lo < y + b.hi && y + b.lo < x + a.hi) return false;
    }
  }
  return true;
}

}  // namespace gw::lift
