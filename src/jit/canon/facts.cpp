// facts.cpp - the flags of KernelInfo, from the finished canonical function. See canon.h and base/kernel_info.h.
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/CFG.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InstIterator.h>

#include "jit/canon/canon.h"

namespace gw::jit::canon {
using namespace llvm;

namespace {

bool is_block_scope(const Instruction& i) {
  SyncScope::ID scope = SyncScope::System;
  if (auto* a = dyn_cast<AtomicRMWInst>(&i)) scope = a->getSyncScopeID();
  else if (auto* c = dyn_cast<AtomicCmpXchgInst>(&i)) scope = c->getSyncScopeID();
  SmallVector<StringRef, 8> names;
  i.getContext().getSyncScopeNames(names);
  return scope < names.size() && names[scope] == StringRef(ir::kScopeBlock.data(), ir::kScopeBlock.size());
}

const Value* written_pointer(const Instruction& i) {
  if (auto* s = dyn_cast<StoreInst>(&i)) return s->getPointerOperand();
  if (auto* a = dyn_cast<AtomicRMWInst>(&i)) return a->getPointerOperand();
  if (auto* c = dyn_cast<AtomicCmpXchgInst>(&i)) return c->getPointerOperand();
  return nullptr;
}

// --- may_spin
//
// A loop can hang a thread that runs alone if the only thing that can end it is a change of memory by somebody else. That takes an exit condition computed from
// memory that others write. Three kinds of loops with such conditions are harmless: those with a bound on the number of iterations, those in which every iteration
// passes a barrier (all threads advance together), and retry loops around compare-and-swap (a failed swap hands over the value that makes the next
// attempt succeed, unless another thread made progress).
class SpinSearch {
 public:
  explicit SpinSearch(const Function& f) : f_(const_cast<Function&>(f)), dt_(f_), li_(dt_), tli_impl_(Triple(f.getParent()->getTargetTriple())), tli_(tli_impl_), ac_(f_), se_(f_, tli_, ac_, dt_, li_) {
    for (const Instruction& i : instructions(f)) {
      if (const Value* p = written_pointer(i)) written_.push_back(address_root(p));
      if (const auto* c = dyn_cast<CallInst>(&i); c && c->getCalledFunction() && !c->getCalledFunction()->isDeclaration()) unknown_writes_ = true;
    }
  }

  bool found() {
    if (none_of(instructions(f_), [&](const Instruction& i) { return waits_for_memory(i); })) return false;
    if (irreducible()) return true;  // no loop structure to reason about
    for (Loop* l : li_.getLoopsInPreorder()) if (spins(*l)) return true;
    return false;
  }

 private:
  bool irreducible() const {
    // A retreating edge whose target does not dominate its source.
    SmallVector<std::pair<const BasicBlock*, const BasicBlock*>, 8> back;
    FindFunctionBackedges(f_, back);
    return any_of(back, [&](auto& e) { return !dt_.dominates(e.second, e.first); });
  }

  // Its value may change because another thread writes.
  bool waits_for_memory(const Instruction& i) const {
    if (isa<AtomicRMWInst, AtomicCmpXchgInst>(i)) return true;
    if (auto* load = dyn_cast<LoadInst>(&i); load && !load->hasMetadata(LLVMContext::MD_invariant_load)) return load->isVolatile() || load->isAtomic() || may_be_written(*load);
    // Results of the runtime (malloc) and of recursive functions. gw.* operations depend on the block only.
    auto* call = dyn_cast<CallInst>(&i);
    return call && !call->getType()->isVoidTy() && call->mayReadFromMemory() && intrinsic_of(*call).id == ir::Intr::None;
  }

  bool spins(Loop& l) {
    const SCEV* most = se_.getSymbolicMaxBackedgeTakenCount(&l);
    if (!isa<SCEVCouldNotCompute>(most)) return false;
    if (passes_barrier(l)) return false;
    SmallVector<BasicBlock*, 4> exits;
    l.getExitingBlocks(exits);
    for (BasicBlock* b : exits) {
      const Instruction* t = b->getTerminator();
      const Value* condition = nullptr;
      if (auto* br = dyn_cast<BranchInst>(t)) condition = br->getCondition();
      if (auto* sw = dyn_cast<SwitchInst>(t)) condition = sw->getCondition();
      // An exit that does not depend on foreign writes ends the loop, or runs forever on a GPU too.
      if (condition && depends_on_others(l, condition)) return true;
    }
    return exits.empty() && writes_or_reads(l);
  }
  static bool writes_or_reads(const Loop& l) {
    return any_of(l.blocks(), [](const BasicBlock* b) { return any_of(*b, [](const Instruction& i) { return i.mayReadOrWriteMemory(); }); });
  }

  bool passes_barrier(const Loop& l) const {
    SmallVector<BasicBlock*, 4> latches;
    l.getLoopLatches(latches);
    for (const BasicBlock* b : l.blocks()) {
      const bool has = any_of(*b, [](const Instruction& i) { const ir::Intr id = intrinsic_of(i).id; return id >= ir::Intr::Barrier && id <= ir::Intr::BarrierOr; });
      if (has && all_of(latches, [&](const BasicBlock* t) { return dt_.dominates(b, t); })) return true;
    }
    return false;
  }

  // Walks the computation of `condition` backwards inside the loop, through phis, and also into the branches that choose between phi inputs.
  bool depends_on_others(const Loop& l, const Value* condition) {
    SmallPtrSet<const Value*, 32> seen;
    SmallVector<const Value*, 32> todo{condition};
    while (!todo.empty()) {
      const auto* i = dyn_cast<Instruction>(todo.pop_back_val());
      if (!i || !l.contains(i) || !seen.insert(i).second) continue;
      if (auto* c = dyn_cast<AtomicCmpXchgInst>(i); c && is_retry(l, *c)) continue;  // succeeds sooner or later, whatever its other operands are
      if (auto* a = dyn_cast<AtomicRMWInst>(i); a && is_ticket(*a)) continue;
      if (waits_for_memory(*i)) return true;
      for (const Use& u : i->operands()) todo.push_back(u.get());
      if (auto* phi = dyn_cast<PHINode>(i)) {
        for (const BasicBlock* b : phi->blocks()) {
          if (auto* br = dyn_cast<BranchInst>(b->getTerminator()); br && br->isConditional()) todo.push_back(br->getCondition());
        }
      }
    }
    return false;
  }

  bool may_be_written(const LoadInst& load) const {
    if (unknown_writes_) return true;
    const Value* root = address_root(load.getPointerOperand());
    if (isa<AllocaInst>(root)) return false;  // nobody else can write it
    const bool shared = root == f_.getArg(1);
    return any_of(written_, [&](const Value* w) {
      if (isa<AllocaInst>(w)) return false;
      if (w == root) return true;
      if (shared || w == f_.getArg(1)) return false;  // %shared is noalias
      return !(isa<GlobalVariable>(root) && isa<GlobalVariable>(w));  // two pointers may be equal, two variables are not
    });
  }

  // while (atomicAdd(&next, 1) < n): the thread's own additions end the loop.
  static bool is_ticket(const AtomicRMWInst& a) {
    const auto* step = dyn_cast<ConstantInt>(a.getValOperand());
    return a.getOperation() == AtomicRMWInst::Add && step && !step->isZero();
  }

  // for (old = first;; old = seen) { seen = cas(p, old, f(old)); if (seen == old) break; }  The compared value is what the last swap saw, or was loaded
  // from the same place in this iteration.
  static bool is_retry(const Loop& l, const AtomicCmpXchgInst& c) {
    const Value* old = c.getCompareOperand();
    while (auto* cast = dyn_cast<CastInst>(old)) old = cast->getOperand(0);
    auto is_seen = [&](const Value* v) {
      while (auto* cast = dyn_cast<CastInst>(v)) v = cast->getOperand(0);
      if (auto* e = dyn_cast<ExtractValueInst>(v)) return e->getAggregateOperand() == &c && e->getIndices()[0] == 0;
      auto* load = dyn_cast<LoadInst>(v);
      return load && l.contains(load) && load->getPointerOperand() == c.getPointerOperand();
    };
    if (is_seen(old)) return true;
    const auto* phi = dyn_cast<PHINode>(old);
    if (!phi || !l.contains(phi)) return false;
    bool all = true, any = false;
    for (unsigned k = 0; k < phi->getNumIncomingValues(); k++) {
      if (!l.contains(phi->getIncomingBlock(k))) continue;
      const bool seen = is_seen(phi->getIncomingValue(k));
      any |= seen;
      all &= seen;
    }
    return any && all;
  }

  Function& f_;
  DominatorTree dt_;
  LoopInfo li_;
  TargetLibraryInfoImpl tli_impl_;
  TargetLibraryInfo tli_;
  AssumptionCache ac_;
  ScalarEvolution se_;
  SmallVector<const Value*, 8> written_;
  bool unknown_writes_ = false;
};

// tid and ctaid of one axis occur only in ctaid * ntid + tid. `other_extent`: ntid or nctaid has a further use.
bool only_global_id(const Function& f, int axis, bool* other_extent) {
  const Instruction *tid = nullptr, *ntid = nullptr, *ctaid = nullptr;
  for (const Instruction& i : instructions(f)) {
    const ir::IntrInfo info = intrinsic_of(i);
    if (info.axis != axis) continue;
    if (info.id == ir::Intr::Tid) tid = &i;
    if (info.id == ir::Intr::Ntid) ntid = &i;
    if (info.id == ir::Intr::Ctaid) ctaid = &i;
    if (info.id == ir::Intr::Nctaid && !i.use_empty()) *other_extent = true;
  }
  auto is_product = [&](const Value* v) {
    auto* m = dyn_cast<BinaryOperator>(v);
    return m && m->getOpcode() == Instruction::Mul && ctaid && ntid && ((m->getOperand(0) == ctaid && m->getOperand(1) == ntid) || (m->getOperand(1) == ctaid && m->getOperand(0) == ntid));
  };
  auto is_gid = [&](const Value* v) {
    auto* a = dyn_cast<BinaryOperator>(v);
    return a && a->getOpcode() == Instruction::Add && tid && ((a->getOperand(0) == tid && is_product(a->getOperand(1))) || (a->getOperand(1) == tid && is_product(a->getOperand(0))));
  };
  if (ntid) *other_extent |= any_of(ntid->users(), [&](const User* u) { return !is_product(u); });
  if (tid && !all_of(tid->users(), is_gid)) return false;
  if (!ctaid) return true;
  return all_of(ctaid->users(), [&](const User* u) { return is_product(u) && all_of(u->users(), is_gid); });
}

}  // namespace

void recompute_flags(const Function& f, KernelInfo* info) {
  const Module& m = *f.getParent();
  const DataLayout& dl = m.getDataLayout();
  KernelInfo& k = *info;
  k.uses_barrier = k.uses_shared = k.uses_warp_ops = k.uses_atomics = k.uses_ordered_atomics = false;
  k.uses_f64 = k.uses_f16 = k.uses_recursion = k.host_visible_effects = false;
  k.local_bytes = 0;

  for (const Function& any : m) {
    for (const Instruction& i : instructions(any)) {
      auto see = [&](const Type* t) {
        if (auto* s = dyn_cast<StructType>(t)) { for (const Type* e : s->elements()) { k.uses_f64 |= e->getScalarType()->isDoubleTy(); k.uses_f16 |= e->getScalarType()->isHalfTy(); } return; }
        k.uses_f64 |= t->getScalarType()->isDoubleTy();
        k.uses_f16 |= t->getScalarType()->isHalfTy() || t->getScalarType()->isBFloatTy();
      };
      see(i.getType());
      for (const Use& u : i.operands()) see(u->getType());

      if (auto* a = dyn_cast<AllocaInst>(&i)) {
        if (const auto size = a->getAllocationSize(dl)) k.local_bytes = uint32_t(alignTo(k.local_bytes, a->getAlign()) + size->getFixedValue());
      }
      if (auto* a = dyn_cast<AtomicRMWInst>(&i)) {
        k.uses_atomics |= !is_block_scope(i);
        k.uses_ordered_atomics |= !i.use_empty() || a->isFloatingPointOperation();
      } else if (isa<AtomicCmpXchgInst>(i)) {
        k.uses_atomics |= !is_block_scope(i);
        k.uses_ordered_atomics = true;  // the last successful swap wins, whether anybody looks at it or not
      }
      auto* call = dyn_cast<CallInst>(&i);
      if (!call || !call->getCalledFunction()) continue;
      const Function* callee = call->getCalledFunction();
      if (!callee->isDeclaration()) { k.uses_recursion = true; continue; }
      const ir::Intr id = intrinsic_of(i).id;
      using ir::Intr;
      k.uses_barrier |= id >= Intr::Barrier && id <= Intr::BarrierOr;
      k.uses_warp_ops |= id == Intr::LaneId || id == Intr::WarpId || id == Intr::NWarpId || id == Intr::ActiveMask || (id >= Intr::WarpSync && id <= Intr::Redux);
      const StringRef name = callee->getName();
      k.host_visible_effects |= name == "gw_rt_vprintf" || name == "gw_rt_malloc" || name == "gw_rt_free" || name == "gw_rt_assert";
    }
  }

  // Shared memory counts as used if an address in it is formed. Barriers get %shared only to tell LLVM what they may touch.
  k.uses_shared = any_of(f.getArg(1)->users(), [](const User* u) {
    const ir::Intr id = intrinsic_of(*u).id;
    return !(id >= ir::Intr::Barrier && id <= ir::Intr::WarpSync);
  });

  k.may_spin = SpinSearch(f).found();
  for (const Function& any : m) if (&any != &f && !any.isDeclaration()) k.may_spin |= SpinSearch(any).found();

  bool other_extent = false;
  k.gid_only = true;
  for (int axis = 0; axis < 3; axis++) k.gid_only &= only_global_id(f, axis, &other_extent);
  if (k.uses_warp_ops || k.uses_barrier || k.uses_shared || k.uses_recursion) k.gid_only = false;
  k.extent_free = k.gid_only && !other_extent;
}

}  // namespace gw::jit::canon
