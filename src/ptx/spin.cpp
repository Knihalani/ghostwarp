#include "ptx/spin.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SetVector.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Analysis/CFG.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PatternMatch.h>

namespace gw::ptx {
namespace {

using llvm::Instruction;
using llvm::Value;

// What identifies the memory behind a pointer: the argument, alloca or variable, or the value an address was loaded from. nullptr if that is unknown.
const Value* memory_root(const Value* pointer) {
  const Value* p = llvm::getUnderlyingObject(pointer, 0);
  const auto* const cast = llvm::dyn_cast<llvm::IntToPtrInst>(p);
  if (!cast) return llvm::isa<llvm::Argument, llvm::AllocaInst, llvm::GlobalVariable>(p) ? p : nullptr;
  const auto* const load = llvm::dyn_cast<llvm::LoadInst>(cast->getOperand(0));
  return load ? load : nullptr;
}

bool reads_what_others_write(const Instruction& i) {
  if (const auto* const load = llvm::dyn_cast<llvm::LoadInst>(&i)) return load->isVolatile();
  return llvm::isa<llvm::AtomicRMWInst, llvm::AtomicCmpXchgInst>(i) && !i.use_empty();
}

class SpinSearch {
 public:
  SpinSearch(const llvm::Function& f, bool module_synchronises) : f_(f), tree_(const_cast<llvm::Function&>(f)), loops_(tree_), synchronises_(module_synchronises) {
    for (const Instruction& i : llvm::instructions(f)) {
      if (!i.mayWriteToMemory() || llvm::isa<llvm::FenceInst>(i)) continue;
      const Value* const p = llvm::getLoadStorePointerOperand(&i);
      if (const auto* const rmw = llvm::dyn_cast<llvm::AtomicRMWInst>(&i)) add_written(rmw->getPointerOperand());
      else if (const auto* const cas = llvm::dyn_cast<llvm::AtomicCmpXchgInst>(&i)) add_written(cas->getPointerOperand());
      else if (p) add_written(p);
    }
  }

  bool run() {
    if (synchronises_) {
      const llvm::ReversePostOrderTraversal<const llvm::Function*> order(&f_);
      if (llvm::containsIrreducibleCFG<const llvm::BasicBlock*>(order, loops_)) return true;
    }
    for (const llvm::Loop* loop : loops_.getLoopsInPreorder()) if (!is_bounded(*loop) && waits(*loop)) return true;
    return false;
  }

 private:
  void add_written(const Value* pointer) {
    const Value* const root = memory_root(pointer);
    if (root) written_.insert(root);
    else writes_anywhere_ = true;
  }

  // ---- counters ----

  // Some exit that every iteration passes compares a counter with a limit.
  bool is_bounded(const llvm::Loop& loop) {
    llvm::SmallVector<llvm::BasicBlock*, 4> exiting, latches;
    loop.getExitingBlocks(exiting);
    loop.getLoopLatches(latches);
    for (const llvm::BasicBlock* block : exiting) {
      const auto* const branch = llvm::dyn_cast<llvm::BranchInst>(block->getTerminator());
      if (!branch || !branch->isConditional()) continue;
      if (!llvm::all_of(latches, [&](const llvm::BasicBlock* l) { return tree_.dominates(block, l); })) continue;
      if (ends_by_counting(loop, branch->getCondition(), !loop.contains(branch->getSuccessor(0)))) return true;
    }
    return false;
  }

  // exits_on: the value of the condition that leaves the loop.
  bool ends_by_counting(const llvm::Loop& loop, const Value* condition, bool exits_on) {
    using namespace llvm::PatternMatch;
    const Value *a, *b;
    if (match(condition, m_Not(m_Value(a)))) return ends_by_counting(loop, a, !exits_on);
    if (exits_on ? match(condition, m_LogicalOr(m_Value(a), m_Value(b))) : match(condition, m_LogicalAnd(m_Value(a), m_Value(b)))) {
      return ends_by_counting(loop, a, exits_on) || ends_by_counting(loop, b, exits_on);
    }
    const auto* const compare = llvm::dyn_cast<llvm::ICmpInst>(condition);
    if (!compare) return false;
    for (const unsigned side : {0u, 1u}) {
      if (!is_counter(loop, compare->getOperand(side))) continue;
      // An order comparison ends whatever the limit does, an equality only if the limit stays where it is.
      if (compare->isRelational() || loop.isLoopInvariant(compare->getOperand(1 - side))) return true;
    }
    return false;
  }

  // i or i + c, where i changes by the same constant in every iteration.
  static bool is_counter(const llvm::Loop& loop, const Value* v) {
    using namespace llvm::PatternMatch;
    while (const auto* const cast = llvm::dyn_cast<llvm::CastInst>(v)) v = cast->getOperand(0);
    const Value* base;
    if (match(v, m_Add(m_Value(base), m_ConstantInt()))) v = base;
    const auto* const phi = llvm::dyn_cast<llvm::PHINode>(v);
    if (!phi || phi->getParent() != loop.getHeader()) return false;
    for (unsigned i = 0; i < phi->getNumIncomingValues(); i++) {
      if (!loop.contains(phi->getIncomingBlock(i))) continue;
      llvm::ConstantInt* step;
      if (!match(phi->getIncomingValue(i), m_Add(m_Specific(phi), m_ConstantInt(step))) || step->isZero()) return false;
    }
    return true;
  }

  // ---- what the exits depend on ----

  bool waits(const llvm::Loop& loop) {
    llvm::SmallSetVector<const Value*, 32> slice;
    const auto add_conditions = [&](const llvm::BasicBlock* from, const llvm::BasicBlock* up_to) {
      // The branches that decide whether control gets to `from`.
      for (const auto* node = tree_.getNode(from); node && loop.contains(node->getBlock()); node = node->getIDom()) {
        const Instruction* const end = node->getBlock()->getTerminator();
        if (const auto* const branch = llvm::dyn_cast<llvm::BranchInst>(end); branch && branch->isConditional()) slice.insert(branch->getCondition());
        if (const auto* const sw = llvm::dyn_cast<llvm::SwitchInst>(end)) slice.insert(sw->getCondition());
        if (node->getBlock() == up_to) break;
      }
    };
    llvm::SmallVector<llvm::BasicBlock*, 4> exiting;
    loop.getExitingBlocks(exiting);
    for (const llvm::BasicBlock* block : exiting) add_conditions(block, loop.getHeader());

    for (size_t at = 0; at < slice.size(); at++) {
      const auto* const i = llvm::dyn_cast<Instruction>(slice[at]);
      if (!i || !loop.contains(i)) continue;
      if (reads_what_others_write(*i)) return true;
      if (const auto* const load = llvm::dyn_cast<llvm::LoadInst>(i)) {
        const Value* const root = memory_root(load->getPointerOperand());
        if (const auto* const private_memory = llvm::dyn_cast_or_null<llvm::AllocaInst>(root)) {
          if (add_private_stores(*private_memory, slice)) return true;
        } else if (!load->hasMetadata(llvm::LLVMContext::MD_invariant_load) && (!root || writes_anywhere_ || written_.contains(root))) {
          return true;
        }
      }
      if (const auto* const call = llvm::dyn_cast<llvm::CallInst>(i); call && call->getCalledFunction() && !call->getCalledFunction()->isDeclaration()) return synchronises_;
      if (const auto* const phi = llvm::dyn_cast<llvm::PHINode>(i)) {
        const auto* const above = tree_.getNode(phi->getParent())->getIDom();
        for (const llvm::BasicBlock* from : phi->blocks()) if (loop.contains(from)) add_conditions(from, above ? above->getBlock() : nullptr);
      }
      slice.insert(i->op_begin(), i->op_end());
    }
    return false;
  }

  // Private memory carries values from the stores into it. Returns true if a function that synchronises may have written it: the result of try_lock().
  bool add_private_stores(const llvm::AllocaInst& a, llvm::SmallSetVector<const Value*, 32>& slice) {
    llvm::SmallSetVector<const Value*, 8> pointers;
    pointers.insert(&a);
    for (size_t at = 0; at < pointers.size(); at++) {
      for (const llvm::User* user : pointers[at]->users()) {
        if (llvm::isa<llvm::GetElementPtrInst, llvm::PtrToIntInst, llvm::IntToPtrInst, llvm::PHINode, llvm::SelectInst, llvm::BinaryOperator>(user)) pointers.insert(user);
        else if (const auto* const store = llvm::dyn_cast<llvm::StoreInst>(user)) slice.insert(store->getValueOperand());
        else if (llvm::isa<llvm::CallInst>(user) && synchronises_) return true;
      }
    }
    return false;
  }

  const llvm::Function& f_;
  const llvm::DominatorTree tree_;
  const llvm::LoopInfo loops_;
  const bool synchronises_;          // some function of the module reads what others write
  llvm::SmallPtrSet<const Value*, 8> written_;  // roots of all stores and atomics
  bool writes_anywhere_ = false;
};

}  // namespace

bool may_spin(const llvm::Module& m) {
  bool synchronises = false;
  for (const llvm::Function& f : m) for (const Instruction& i : llvm::instructions(f)) synchronises |= reads_what_others_write(i);
  for (const llvm::Function& f : m) if (!f.isDeclaration() && SpinSearch(f, synchronises).run()) return true;
  return false;
}

}  // namespace gw::ptx
