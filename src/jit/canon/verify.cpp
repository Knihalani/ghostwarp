// verify.cpp - verify_canonical(): the contract of base/kernel_ir.h, checked.
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <string>
#include <tuple>

#include "jit/canon/canon.h"
#include "jit/canonical.h"

namespace gw::jit {
using namespace llvm;

namespace {

std::string check(const Function& f, const KernelInfo& info) {
  const Module& m = *f.getParent();
  std::string text;
  raw_string_ostream os(text);
  if (verifyFunction(f, &os)) return "invalid IR: " + os.str();
  if (f.getName() != info.name) return "the function is not called like the kernel";
  if (f.arg_size() != 2 || !f.getArg(0)->getType()->isPointerTy() || !f.getArg(1)->getType()->isPointerTy() || !f.getReturnType()->isVoidTy()) return "wrong signature";
  if (!f.getArg(1)->hasNoAliasAttr()) return "%shared is not noalias";

  unsigned returns = 0;
  SmallPtrSet<const BasicBlock*, 32> reachable;
  SmallVector<const BasicBlock*, 32> todo{&f.getEntryBlock()};
  while (!todo.empty()) {
    const BasicBlock* b = todo.pop_back_val();
    if (reachable.insert(b).second) todo.append(succ_begin(b), succ_end(b));
  }
  if (reachable.size() != f.size()) return "unreachable block";

  struct Seen { Slot slot; unsigned loads = 0; };
  std::vector<Seen> slots;
  for (const Slot& s : info.slots) slots.push_back({s, 0});
  for (size_t i = 1; i < slots.size(); i++) {
    auto key = [](const Slot& s) { return std::tuple(s.source, s.index, s.offset, s.size); };
    if (!(key(slots[i - 1].slot) < key(slots[i].slot))) return "slots are not sorted";
  }
  if (!std::is_sorted(info.globals.begin(), info.globals.end())) return "globals are not sorted";

  for (const Instruction& i : instructions(f)) {
    if (isa<ReturnInst>(i)) returns++;
    if (isa<UnreachableInst>(i)) return "`unreachable`";
    if (auto* s = dyn_cast<SwitchInst>(&i); s && s->getNumCases() < 4) return "switch with fewer than 4 cases";
    if (isa<AllocaInst>(i) && i.getParent() != &f.getEntryBlock()) return "alloca outside the entry block";
    if (auto* call = dyn_cast<CallBase>(&i)) {
      const Function* callee = call->getCalledFunction();
      if (!callee) return "indirect call or inline assembly";
      const ir::Intr id = canon::intrinsic_of(i).id;
      if ((id >= ir::Intr::Barrier && id <= ir::Intr::WarpSync) && call->getArgOperand(call->arg_size() - 1) != f.getArg(1)) return "barrier without %shared as its last argument";
      if (id == ir::Intr::Exit) return "gw.exit in the kernel itself";
      if (callee->getName().starts_with("gw.") && id == ir::Intr::None) return "unknown function " + callee->getName().str();
      if (!callee->isDeclaration() && !info.uses_recursion) return "call of a device function";
    }
    if (isa<FPMathOperator>(i) && i.getFastMathFlags().any()) return "fast-math flags";
    if (canon::is_const_load(i) && !i.hasMetadata(LLVMContext::MD_invariant_load)) return "load of a .const variable that is not invariant";

    const std::optional<canon::FixedLoad> l = canon::fixed_load(i, f);
    if (!l) continue;
    const auto at = std::find_if(slots.begin(), slots.end(), [&](const Seen& s) {
      if (s.slot.offset != l->offset || s.slot.size != l->size || (s.slot.source == Slot::Const) != (l->variable != nullptr)) return false;
      return !l->variable || (s.slot.index < info.globals.size() && info.globals[s.slot.index] == l->variable->getName());
    });
    if (at == slots.end()) return "a load from a fixed place is not in the list of slots";
    if (i.getParent() != &f.getEntryBlock()) return "slot loaded outside the entry block";
    if (!i.hasMetadata(LLVMContext::MD_invariant_load)) return "slot load is not invariant";
    at->loads++;
  }
  if (returns != 1) return "not exactly one return";
  for (const Seen& s : slots) {
    if (s.loads != 1) return "slot is loaded " + std::to_string(s.loads) + " times";
    if (s.slot.source == Slot::Param) {
      if (s.slot.index >= info.params.size()) return "slot of an unknown parameter";
      const ParamInfo& p = info.params[s.slot.index];
      if (s.slot.offset < p.offset || s.slot.offset + s.slot.size > p.offset + p.size) return "slot outside of its parameter";
    }
  }
  for (const GlobalVariable& g : m.globals()) {
    if (!std::binary_search(info.globals.begin(), info.globals.end(), g.getName().str())) return "module variable " + g.getName().str() + " is not listed";
  }
  for (const std::string& g : info.globals) if (!m.getNamedValue(g)) return "listed module variable " + g + " does not occur";
  return {};
}

}  // namespace

const char* verify_canonical(const Function& f, const KernelInfo& info) {
  static thread_local std::string why;
  why = check(f, info);
  return why.empty() ? nullptr : why.c_str();
}

}  // namespace gw::jit
