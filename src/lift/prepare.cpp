// The copy of a kernel that the evaluator walks: no stack slots, no switches, loops with one preheader, one latch and one exit where possible. Nothing here changes
// the order of floating-point operations or of memory accesses.
#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <llvm/Transforms/Utils/LCSSA.h>
#include <llvm/Transforms/Utils/LoopSimplify.h>
#include <llvm/Transforms/Utils/LowerSwitch.h>
#include <llvm/Transforms/Utils/ValueMapper.h>

#include "lift/evaluate.h"

namespace gw::lift {

using namespace llvm;

// Declares in `to` whatever `v` refers to outside its function.
static bool declare_globals(const Value* v, Module& to, ValueToValueMapTy& map, int depth = 0) {
  if (const auto* g = dyn_cast<GlobalValue>(v)) {
    if (map.count(g)) return true;
    if (const auto* f = dyn_cast<Function>(g)) {
      Function* copy = Function::Create(f->getFunctionType(), GlobalValue::ExternalLinkage, f->getName(), to);
      copy->copyAttributesFrom(f);
      copy->setPersonalityFn(nullptr);
      map[g] = copy;
      return true;
    }
    const auto* var = dyn_cast<GlobalVariable>(g);
    if (!var) return false;
    map[g] = new GlobalVariable(to, var->getValueType(), var->isConstant(), GlobalValue::ExternalLinkage, nullptr, var->getName());
    return true;
  }
  const auto* c = dyn_cast<Constant>(v);
  if (!c) return true;
  return depth < 8 && std::all_of(c->op_begin(), c->op_end(), [&](const Use& u) { return declare_globals(u.get(), to, map, depth + 1); });
}

// Structs of floats are copied into shared memory as pairs of 64-bit integers. Splits such copies, so that a later load of a float finds its store.
static void split_copies(Function& F) {
  Argument* shared = F.getArg(1);
  bool any_float = false;
  std::vector<LoadInst*> copies;
  for (Instruction& I : instructions(F)) {
    auto* l = dyn_cast<LoadInst>(&I);
    if (!l) continue;
    any_float |= l->getType()->isFloatTy();
    if (!l->getType()->isIntegerTy(64) || !l->isSimple() || l->use_empty()) continue;
    if (all_of(l->users(), [&](User* u) {
          auto* s = dyn_cast<StoreInst>(u);
          return s && s->isSimple() && s->getValueOperand() == l && getUnderlyingObject(s->getPointerOperand(), 0) == shared;
        }))
      copies.push_back(l);
  }
  if (!any_float) return;
  const auto half = [](IRBuilder<>& b, Value* p, int i) { return b.CreateGEP(b.getInt8Ty(), p, b.getInt64(uint64_t(4 * i))); };
  for (LoadInst* l : copies) {
    IRBuilder<> at_load(l);
    Value* part[2];
    for (int i : {0, 1}) part[i] = at_load.CreateAlignedLoad(at_load.getFloatTy(), half(at_load, l->getPointerOperand(), i), Align(4));
    for (User* u : make_early_inc_range(l->users())) {
      auto* s = cast<StoreInst>(u);
      IRBuilder<> at_store(s);
      for (int i : {0, 1}) at_store.CreateAlignedStore(part[i], half(at_store, s->getPointerOperand(), i), Align(4));
      s->eraseFromParent();
    }
    l->eraseFromParent();
  }
}

std::unique_ptr<Module> prepare(const Function& kernel) {
  auto module = std::make_unique<Module>("lift", kernel.getContext());
  module->setDataLayout(kernel.getParent()->getDataLayout());
  module->setTargetTriple(kernel.getParent()->getTargetTriple());
  ValueToValueMapTy map;
  for (const Instruction& I : instructions(kernel))
    for (const Use& u : I.operands())
      if (!declare_globals(u.get(), *module, map)) return nullptr;
  Function* F = Function::Create(kernel.getFunctionType(), GlobalValue::ExternalLinkage, "kernel", *module);
  for (unsigned i = 0; i < kernel.arg_size(); i++) map[kernel.getArg(i)] = F->getArg(i);
  SmallVector<ReturnInst*, 4> returns;
  CloneFunctionInto(F, &kernel, map, CloneFunctionChangeType::DifferentModule, returns);
  split_copies(*F);

  PassBuilder builder;
  LoopAnalysisManager loops;
  FunctionAnalysisManager functions;
  CGSCCAnalysisManager components;
  ModuleAnalysisManager modules;
  builder.registerModuleAnalyses(modules);
  builder.registerCGSCCAnalyses(components);
  builder.registerFunctionAnalyses(functions);
  builder.registerLoopAnalyses(loops);
  builder.crossRegisterProxies(loops, functions, components, modules);
  FunctionPassManager passes;
  passes.addPass(LowerSwitchPass());
  passes.addPass(EarlyCSEPass());  // also drops dead address arithmetic that would keep a stack slot alive
  passes.addPass(SROAPass(SROAOptions::ModifyCFG));
  passes.addPass(EarlyCSEPass());
  passes.addPass(SimplifyCFGPass(SimplifyCFGOptions().convertSwitchToLookupTable(false).hoistCommonInsts(false).sinkCommonInsts(false).speculateBlocks(false)));
  passes.addPass(LoopSimplifyPass());
  passes.addPass(LCSSAPass());
  passes.run(*F, functions);
  return module;
}

}  // namespace gw::lift
