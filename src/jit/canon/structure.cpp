// structure.cpp - calls, exits and attributes. See canon.h.
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <llvm/Transforms/Utils/Local.h>

#include <functional>

#include "jit/canon/canon.h"

namespace gw::jit::canon {
using namespace llvm;

ir::IntrInfo intrinsic_of(const Value& i) {
  const auto* call = dyn_cast<CallInst>(&i);
  const Function* callee = call ? call->getCalledFunction() : nullptr;
  if (!callee || !callee->isDeclaration()) return {};
  const StringRef name = callee->getName();
  return ir::parse({name.data(), name.size()});
}
bool calls_runtime(const Value& i, StringRef name) {
  const auto* call = dyn_cast<CallInst>(&i);
  const Function* callee = call ? call->getCalledFunction() : nullptr;
  return callee && callee->isDeclaration() && callee->getName() == name;
}

namespace {

// Functions that can reach themselves through direct calls.
class Recursion {
 public:
  bool recursive(Function* f) {
    if (auto it = known_.find(f); it != known_.end()) return it->second;
    SmallPtrSet<Function*, 8> seen;
    SmallVector<Function*, 8> todo{f};
    bool found = false;
    while (!todo.empty() && !found) {
      for (Instruction& i : instructions(todo.pop_back_val())) {
        auto* call = dyn_cast<CallBase>(&i);
        Function* callee = call ? call->getCalledFunction() : nullptr;
        if (!callee || callee->isDeclaration()) continue;
        if (callee == f) { found = true; break; }
        if (seen.insert(callee).second) todo.push_back(callee);
      }
    }
    return known_[f] = found;
  }

 private:
  DenseMap<Function*, bool> known_;
};

BasicBlock* return_block(Function& f) {
  for (BasicBlock& b : f) if (isa<ReturnInst>(b.getTerminator()) && b.size() == 1) return &b;
  auto* b = BasicBlock::Create(f.getContext(), "exit", &f);
  ReturnInst::Create(f.getContext(), b);
  return b;
}

}  // namespace

gwResult inline_calls(Function& kernel, std::string* why) {
  Recursion recursion;
  // Callees of inlined code are appended to the list, so one pass over the growing list is enough.
  SmallVector<CallBase*, 16> calls;
  auto wanted = [&](Instruction& i) -> CallBase* {
    auto* call = dyn_cast<CallBase>(&i);
    Function* callee = call ? call->getCalledFunction() : nullptr;
    return callee && !callee->isDeclaration() && !recursion.recursive(callee) ? call : nullptr;
  };
  for (Instruction& i : instructions(kernel)) {
    auto* call = dyn_cast<CallBase>(&i);
    if (call && call->isInlineAsm()) { *why = "inline assembly"; return GW_ERROR_NOT_SUPPORTED; }
    if (call && !call->getCalledFunction()) { *why = "indirect call"; return GW_ERROR_NOT_SUPPORTED; }
    if (CallBase* c = wanted(i)) calls.push_back(c);
  }
  constexpr size_t kMaxCalls = 20000;  // exponential call trees would eat all memory
  for (size_t n = 0; n < calls.size(); n++) {
    if (n > kMaxCalls) { *why = "too many nested calls to inline"; return GW_ERROR_NOT_SUPPORTED; }
    InlineFunctionInfo info;
    const InlineResult r = InlineFunction(*calls[n], info);
    if (!r.isSuccess()) { *why = std::string("cannot inline: ") + r.getFailureReason(); return GW_ERROR_NOT_SUPPORTED; }
    for (CallBase* c : info.InlinedCallSites) if (wanted(*c)) calls.push_back(c);
  }
  return GW_OK;
}

void drop_unreachable(Function& kernel) {
  Module& m = *kernel.getParent();
  SmallPtrSet<GlobalValue*, 16> live{&kernel};
  SmallVector<Function*, 8> todo{&kernel};
  std::function<void(Value*)> visit = [&](Value* v) {
    auto* c = dyn_cast<Constant>(v);
    if (!c) return;
    if (auto* g = dyn_cast<GlobalValue>(c)) {
      if (live.insert(g).second) if (auto* f = dyn_cast<Function>(g)) todo.push_back(f);
      return;
    }
    for (Use& u : c->operands()) visit(u.get());
  };
  while (!todo.empty()) {
    for (Instruction& i : instructions(todo.pop_back_val())) for (Use& u : i.operands()) visit(u.get());
  }
  SmallVector<GlobalValue*, 16> dead;
  for (Function& f : m) if (!live.count(&f)) dead.push_back(&f);
  for (GlobalVariable& g : m.globals()) if (!live.count(&g)) dead.push_back(&g);
  for (GlobalAlias& a : m.aliases()) if (!live.count(&a)) dead.push_back(&a);
  for (GlobalValue* g : dead) {  // dead functions may refer to each other
    if (auto* f = dyn_cast<Function>(g)) f->deleteBody();
    if (auto* v = dyn_cast<GlobalVariable>(g)) v->setInitializer(nullptr);
  }
  for (GlobalValue* g : dead) {
    g->removeDeadConstantUsers();
    if (g->use_empty()) g->eraseFromParent();
  }
  SmallVector<NamedMDNode*, 4> metadata;
  for (NamedMDNode& n : m.named_metadata()) metadata.push_back(&n);
  for (NamedMDNode* n : metadata) n->eraseFromParent();
}

void lower_exits(Function& kernel) {
  // The first instruction of each block that ends the thread. What follows it in the block never runs.
  SmallVector<Instruction*, 4> ends;
  for (BasicBlock& b : kernel) {
    for (Instruction& i : b) {
      if (!isa<UnreachableInst>(i) && intrinsic_of(i).id != ir::Intr::Exit) continue;
      ends.push_back(&i);
      break;
    }
  }
  if (ends.empty()) return;
  auto* exit = BasicBlock::Create(kernel.getContext(), "exit", &kernel);
  ReturnInst::Create(kernel.getContext(), exit);
  for (Instruction* i : ends) {
    BasicBlock* b = i->getParent();
    for (BasicBlock* s : successors(b)) s->removePredecessor(b);
    while (true) {
      Instruction& last = b->back();
      const bool done = &last == i;
      if (!last.use_empty()) last.replaceAllUsesWith(PoisonValue::get(last.getType()));
      last.eraseFromParent();
      if (done) break;
    }
    BranchInst::Create(exit, b);
  }
  removeUnreachableBlocks(kernel);
}

void unify_returns(Function& f) {
  SmallVector<BasicBlock*, 4> returns;
  for (BasicBlock& b : f) if (isa<ReturnInst>(b.getTerminator())) returns.push_back(&b);
  if (returns.size() < 2) return;
  BasicBlock* exit = return_block(f);
  for (BasicBlock* b : returns) {
    if (b == exit) continue;
    b->getTerminator()->eraseFromParent();
    BranchInst::Create(exit, b);
  }
}

void lower_small_switches(Function& f) {
  SmallVector<SwitchInst*, 4> small;
  for (BasicBlock& b : f) if (auto* s = dyn_cast<SwitchInst>(b.getTerminator()); s && s->getNumCases() < 4) small.push_back(s);
  for (SwitchInst* s : small) {
    // A chain of comparisons in the order of the cases. Phi entries move from the switch to the comparison that takes the edge.
    BasicBlock* from = s->getParent();
    BasicBlock* other = s->getDefaultDest();
    Value* key = s->getCondition();
    struct Case { ConstantInt* value; BasicBlock* to; };
    SmallVector<Case, 4> cases;
    for (auto& c : s->cases()) cases.push_back({c.getCaseValue(), c.getCaseSuccessor()});
    // The value every phi receives from `from`, before edges change.
    struct Incoming { PHINode* phi; Value* value; };
    SmallVector<Incoming, 8> incoming;
    SmallPtrSet<BasicBlock*, 4> targets{other};
    for (const Case& c : cases) targets.insert(c.to);
    for (BasicBlock& t : f) {
      if (!targets.count(&t)) continue;
      for (PHINode& p : t.phis()) {
        incoming.push_back({&p, p.getIncomingValueForBlock(from)});
        while (p.getBasicBlockIndex(from) >= 0) p.removeIncomingValue(from, false);
      }
    }
    auto edge = [&](BasicBlock* source, BasicBlock* to) { for (const Incoming& i : incoming) if (i.phi->getParent() == to) i.phi->addIncoming(i.value, source); };
    s->eraseFromParent();
    BasicBlock* at = from;
    if (cases.empty()) { BranchInst::Create(other, at); edge(at, other); }
    for (size_t n = 0; n < cases.size(); n++) {
      const bool last = n + 1 == cases.size();
      BasicBlock* next = last ? other : BasicBlock::Create(f.getContext(), "case", &f, at->getNextNode());
      IRBuilder<> b(at);
      if (cases[n].to == next) {
        b.CreateBr(next);
        edge(at, next);
      } else {
        b.CreateCondBr(b.CreateICmpEQ(key, cases[n].value), cases[n].to, next);
        edge(at, cases[n].to);
        if (last) edge(at, next);
      }
      at = next;
    }
  }
}

void normalise_attributes(Module& m) {
  LLVMContext& c = m.getContext();
  for (Function& f : m) {
    if (!f.isDeclaration() || f.isIntrinsic()) continue;
    const StringRef name = f.getName();
    const ir::IntrInfo info = ir::parse({name.data(), name.size()});
    AttrBuilder a(c);
    a.addAttribute(Attribute::NoUnwind);
    using ir::Intr;
    if (info) {
      const bool control = info.id == Intr::Trap || info.id == Intr::Exit;
      const bool synchronises = info.id >= Intr::Barrier && info.id <= Intr::WarpSync;
      if (info.convergent) {
        a.addAttribute(Attribute::Convergent);
        a.addAttribute(Attribute::NoMerge);  // two calls in the arms of a branch are two different warp operations
      }
      if (!control && !synchronises) {
        a.addMemoryAttr(MemoryEffects::none());
        a.addAttribute(Attribute::WillReturn);
        if (!info.convergent) a.addAttribute(Attribute::Speculatable);
      }
    } else if (name.starts_with("__gw_") || name.starts_with("__nv_")) {
      a.addMemoryAttr(MemoryEffects::none());
      a.addAttribute(Attribute::WillReturn);
    }
    f.setAttributes(AttributeList::get(c, AttributeList::FunctionIndex, a));
  }
}

void drop_inbounds(Function& f) {
  for (Instruction& i : instructions(f)) if (auto* g = dyn_cast<GetElementPtrInst>(&i)) g->setIsInBounds(false);
}

void drop_foreign_assumptions(Function& f) {
  drop_inbounds(f);
  for (Instruction& i : instructions(f)) {
    i.setMetadata(LLVMContext::MD_tbaa, nullptr);
    i.setMetadata(LLVMContext::MD_tbaa_struct, nullptr);
    i.setMetadata(LLVMContext::MD_alias_scope, nullptr);
    i.setMetadata(LLVMContext::MD_noalias, nullptr);
    i.setDebugLoc(DebugLoc());
  }
}

}  // namespace gw::jit::canon
