// canonical.cpp - drives the steps in canon/ until the kernel stops changing.
#include "jit/canonical.h"

#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/CorrelatedValuePropagation.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/GVN.h>
#include <llvm/Transforms/Scalar/SCCP.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>

#include "jit/canon/canon.h"

namespace gw::jit {
using namespace llvm;

namespace {

// LLVM's analyses for one module.
class Passes {
 public:
  Passes() {
    pb_.registerModuleAnalyses(mam_);
    pb_.registerCGSCCAnalyses(cam_);
    pb_.registerFunctionAnalyses(fam_);
    pb_.registerLoopAnalyses(lam_);
    pb_.crossRegisterProxies(lam_, fam_, cam_, mam_);
  }
  template <class Add> void run(Function& f, Add add) {
    FunctionPassManager fpm;
    add(fpm);
    fpm.run(f, fam_);
    fam_.clear(f, f.getName());  // our own steps change functions behind the back of the analyses
  }

 private:
  LoopAnalysisManager lam_;
  FunctionAnalysisManager fam_;
  CGSCCAnalysisManager cam_;
  ModuleAnalysisManager mam_;
  PassBuilder pb_;
};

// Registers become values. Nothing else changes yet: `contract` flags are still in place.
void promote_registers(FunctionPassManager& p) { p.addPass(SROAPass(SROAOptions::ModifyCFG)); }

// Integer and control-flow clean-up, run while floating-point arithmetic is hidden. Loads are never moved: hoisting a load out of a loop that waits for another
// thread would make it wait forever.
void simplify(FunctionPassManager& p) {
  GVNOptions no_memory;
  no_memory.setPRE(false).setLoadPRE(false).setMemDep(false);
  p.addPass(EarlyCSEPass());
  p.addPass(InstCombinePass());
  p.addPass(SimplifyCFGPass());
  p.addPass(SCCPPass());
  p.addPass(CorrelatedValuePropagationPass());
  p.addPass(InstCombinePass());
  p.addPass(GVNPass(no_memory));
  p.addPass(SimplifyCFGPass());
  p.addPass(ADCEPass());
}

std::string text_of(const Module& m) {
  std::string s;
  raw_string_ostream os(s);
  for (const Function& f : m) if (!f.isDeclaration()) f.print(os);
  return os.str();
}

template <class Fn> void for_each_body(Module& m, Fn fn) {
  for (Function& f : m) if (!f.isDeclaration()) fn(f);
}

Error refuse(const KernelInfo& info, const std::string& why) { return unsupported("kernel " + info.name + ": " + why); }

}  // namespace

Expected<Function*> canonicalise(Module& m, KernelInfo* info) {
  Function* kernel = m.getFunction(info->name);
  if (!kernel || kernel->isDeclaration()) return Error{GW_ERROR_NOT_FOUND, "kernel " + info->name + " is not in the module"};
  if (kernel->arg_size() != 2) return refuse(*info, "not in the form after lowering (two pointer arguments)");
  std::string why;
  Passes passes;
  // Values and blocks that appear from here on get no names: a counter in a name would make every round look different from the last one.
  struct NoNames {
    LLVMContext& ctx;
    const bool before = ctx.shouldDiscardValueNames();
    explicit NoNames(LLVMContext& c) : ctx(c) { ctx.setDiscardValueNames(true); }
    ~NoNames() { ctx.setDiscardValueNames(before); }
  } no_names(m.getContext());

  // Address zero is a fault to report, not undefined behaviour that LLVM may exploit.
  for_each_body(m, [&](Function& f) {
    if (&f != kernel) f.setLinkage(GlobalValue::InternalLinkage);
    f.addFnAttr(Attribute::NullPointerIsValid);
    canon::drop_foreign_assumptions(f);
  });
  kernel->addParamAttr(0, Attribute::NoAlias);
  kernel->addParamAttr(0, Attribute::ReadOnly);
  kernel->addParamAttr(1, Attribute::NoAlias);

  // LLVM simplifies as it inlines, so arithmetic is hidden from the start.
  canon::HeldFp fp(info->ftz);
  fp.hold(m);
  if (canon::inline_calls(*kernel, &why) != GW_OK) return refuse(*info, why);
  canon::drop_unreachable(*kernel);
  canon::normalise_attributes(m);
  canon::lower_exits(*kernel);
  for_each_body(m, [&](Function& f) { passes.run(f, promote_registers); });
  fp.release(m);
  for_each_body(m, [&](Function& f) { canon::resolve_contraction(f); });

  // A handful of rounds is normal; the bound only stops two passes that undo each other.
  if (canon::hoist_slots(*kernel, &why) != GW_OK) return refuse(*info, why);
  std::string before = text_of(m);
  constexpr int kMaxRounds = 12;
  for (int round = 0; round < kMaxRounds; round++) {
    fp.hold(m);
    canon::rebuild_addresses(*kernel, *info);
    for_each_body(m, [&](Function& f) {
      passes.run(f, promote_registers);  // arrays whose addresses were integers until now
      passes.run(f, simplify);
    });
    canon::gather_global_ids(*kernel);
    // Always the last word: InstCombine moves values with a single use into the block of that use.
    if (canon::hoist_slots(*kernel, &why) != GW_OK) return refuse(*info, why);
    fp.release(m);
    canon::lower_exits(*kernel);  // the default of a switch that covers everything has become `unreachable`
    for_each_body(m, [&](Function& f) {
      canon::drop_inbounds(f);
      canon::unify_returns(f);
      canon::lower_small_switches(f);
    });
    std::string after = text_of(m);
    if (after == before) break;
    before = std::move(after);
  }
  canon::drop_unreachable(*kernel);
  if (none_of(*kernel, [](const BasicBlock& b) { return isa<ReturnInst>(b.getTerminator()); })) return refuse(*info, "no thread ever returns");

  canon::recompute_flags(*kernel, info);
  canon::list_slots(*kernel, info);
  uint32_t bytes = 0;
  for (const ParamInfo& p : info->params) bytes = std::max(bytes, p.offset + p.size);
  info->param_bytes = std::max(info->param_bytes, bytes);
  std::string broken;
  raw_string_ostream os(broken);
  if (verifyModule(m, &os)) return refuse(*info, "canonicalisation produced invalid IR: " + os.str());
  return kernel;
}

}  // namespace gw::jit
