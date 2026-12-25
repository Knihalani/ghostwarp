// summarise(): one walk over the canonical IR of a kernel.
#include "analysis/summary.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Analysis/CFG.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cstring>

#include "analysis/symbolic.h"
#include "base/kernel_ir.h"

namespace gw::analysis {
using namespace llvm;
namespace {

// The call of a gw.* function, or None.
ir::IntrInfo intrinsic(const Instruction& i) {
  const auto* c = dyn_cast<CallInst>(&i);
  const Function* f = c ? c->getCalledFunction() : nullptr;
  return f ? ir::parse(std::string_view(f->getName())) : ir::IntrInfo{};
}
StringRef callee_name(const Instruction& i) {
  const auto* c = dyn_cast<CallInst>(&i);
  const Function* f = c ? c->getCalledFunction() : nullptr;
  return f ? f->getName() : StringRef();
}
bool is_math_call(const Instruction& i) {
  const StringRef name = callee_name(i);
  return name.starts_with("__gw_") || name.starts_with("__nv_") || intrinsic(i).id == ir::Intr::Approx;
}

// atomicrmw operations that give the same result in any order.
bool commutes(const AtomicRMWInst& a) {
  if (!a.use_empty()) return false;
  switch (a.getOperation()) {
    case AtomicRMWInst::Add:
    case AtomicRMWInst::Sub:
    case AtomicRMWInst::And:
    case AtomicRMWInst::Or:
    case AtomicRMWInst::Xor:
    case AtomicRMWInst::Max:
    case AtomicRMWInst::Min:
    case AtomicRMWInst::UMax:
    case AtomicRMWInst::UMin:
    case AtomicRMWInst::FMax:
    case AtomicRMWInst::FMin: return true;
    default: return false;
  }
}
// Operations of different widths on the same bytes do not commute (carries), so the width is part of the code: opcode + 1 for 4 bytes, as documented, plus 64
// for 8, 128 for 2 and 192 for 1 byte.
uint8_t atomic_code(const AtomicRMWInst& a, uint32_t width) {
  return uint8_t((unsigned(a.getOperation()) + 1) | (width == 4 ? 0 : width == 8 ? 64 : width == 2 ? 128 : 192));
}

// Which values differ between the threads of a block that run in step, and which between any two threads. Conservative: "varying" when unsure.
class Varying {
 public:
  Varying(Function& f, const Analyses& a, const KernelInfo& info) : a_(a) {
    // Values only ever become varying, so this ends.
    for (bool changed = true; changed;) {
      changed = false;
      for (BasicBlock* b : ReversePostOrderTraversal<Function*>(&f))
        for (Instruction& i : *b)
          if (!set_.contains(&i) && varies(i, f, info)) { set_.insert(&i); changed = true; }
    }
  }
  bool operator()(const Value* v) const { return set_.contains(v); }

 private:
  bool varies(const Instruction& i, const Function& f, const KernelInfo& info) const {
    if (slot_of(&i, f, info) >= 0) return false;
    switch (const ir::IntrInfo in = intrinsic(i); in.id) {
      case ir::Intr::None: break;
      case ir::Intr::Ntid:
      case ir::Intr::Nctaid:
      case ir::Intr::NWarpId:
      case ir::Intr::DynShared:
      case ir::Intr::SharedSize:
      case ir::Intr::GridId: return false;
      case ir::Intr::Tid:
      case ir::Intr::Ctaid:
      case ir::Intr::LaneId:
      case ir::Intr::WarpId: return true;
      default: return in.convergent ? !i.getType()->isVoidTy() : any_operand(i);
    }
    if (isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i) || isa<AllocaInst>(i)) return true;
    if (const auto* p = dyn_cast<PHINode>(&i)) return any_operand(i) || joins_divergent_paths(*p);
    if (isa<CallInst>(i) && !i.getType()->isVoidTy() && i.mayReadOrWriteMemory()) return true;
    return any_operand(i);
  }
  bool any_operand(const Instruction& i) const {
    const Loop* here = a_.loops.getLoopFor(i.getParent());
    return std::any_of(i.op_begin(), i.op_end(), [&](const Use& u) { return set_.contains(u.get()) || left_loop_at_different_times(u.get(), here); });
  }
  // Used outside a loop that its threads leave in different iterations, even a uniform value of the loop differs between them.
  bool left_loop_at_different_times(const Value* v, const Loop* user) const {
    const auto* d = dyn_cast<Instruction>(v);
    if (!d) return false;
    for (const Loop* l = a_.loops.getLoopFor(d->getParent()); l && !l->contains(user); l = l->getParentLoop())
      if (varying_exit(l)) return true;
    return false;
  }
  // Does a varying branch between the join and its dominator decide where the threads come from?
  bool joins_divergent_paths(const PHINode& p) const {
    const BasicBlock* join = p.getParent();
    const DomTreeNode* node = a_.dom.getNode(join);
    if (!node || !node->getIDom()) return false;
    const BasicBlock* top = node->getIDom()->getBlock();
    const Loop* l = a_.loops.getLoopFor(join);
    const bool header = l && l->getHeader() == join;
    SmallPtrSet<const BasicBlock*, 16> seen;
    SmallVector<const BasicBlock*, 16> work;
    for (const BasicBlock* b : predecessors(join))
      if (!(header && l->contains(b))) work.push_back(b);
    if (header && work.size() < 2) return false;
    while (!work.empty()) {
      const BasicBlock* b = work.pop_back_val();
      if (!seen.insert(b).second) continue;
      if (varying_branch(b)) return true;
      if (b != top) work.append(pred_begin(b), pred_end(b));
    }
    return false;
  }
  bool varying_branch(const BasicBlock* b) const {
    const Instruction* t = b->getTerminator();
    if (const auto* br = dyn_cast<BranchInst>(t)) return br->isConditional() && set_.contains(br->getCondition());
    if (const auto* s = dyn_cast<SwitchInst>(t)) return set_.contains(s->getCondition());
    return false;
  }

 public:
  bool varying_exit(const Loop* l) const {
    SmallVector<BasicBlock*, 4> exiting;
    l->getExitingBlocks(exiting);
    // An exit that only some threads reach is a varying exit, too.
    return std::any_of(exiting.begin(), exiting.end(), [&](const BasicBlock* b) {
      if (varying_branch(b)) return true;
      for (const BasicBlock* x : l->blocks())
        if (x != b && varying_branch(x) && !a_.dom.dominates(b, l->getLoopLatch() ? l->getLoopLatch() : l->getHeader())) return true;
      return false;
    });
  }

 private:
  const Analyses& a_;
  SmallPtrSet<const Value*, 32> set_;
};

class Summariser {
 public:
  Summariser(const Function& f, const KernelInfo& info)
      : f_(const_cast<Function&>(f)), info_(info), a_(f_), symbolic_(f_, info, a_), varying_(f_, a_, info) {}  // the analyses do not change the function

  KernelSummary run() {
    count();
    footprint();
    order();
    loops();
    s_.rebasable.assign(info_.slots.size(), 0);
    for (size_t i = 0; i < info_.slots.size(); i++) s_.rebasable[i] = s_.footprint.known && info_.slots[i].kind == ParamKind::Pointer && rebasable(int(i));
    s_.reads_own_writes = reads_own_writes();
    s_.cost = cost(nullptr);
    if (has_unknown(s_.cost)) s_.cost = {};
    return std::move(s_);
  }

 private:
  void count() {
    s_.instructions = f_.getInstructionCount();
    for (const Instruction& i : instructions(f_)) {
      s_.loads += isa<LoadInst>(i);
      s_.stores += isa<StoreInst>(i);
      s_.math_calls += is_math_call(i);
      const auto* call = dyn_cast<IntrinsicInst>(&i);
      const ir::Intr id = intrinsic(i).id;
      s_.fp_ops += (isa<BinaryOperator>(i) && i.getType()->isFloatingPointTy()) || isa<UnaryOperator>(i) || (call && call->getType()->isFloatingPointTy()) ||
                   id == ir::Intr::FMin || id == ir::Intr::FMax || id == ir::Intr::Rnd;
    }
    ReversePostOrderTraversal<Function*> order(&f_);
    s_.irreducible = containsIrreducibleCFG<BasicBlock*, ReversePostOrderTraversal<Function*>, LoopInfo>(order, a_.loops);
  }

  // ---- footprint
  void footprint() {
    bool known = true;
    for (Instruction& i : instructions(f_)) {
      const Value* pointer = nullptr;
      Access a;
      if (const auto* x = dyn_cast<LoadInst>(&i)) {
        if (slot_of(x, f_, info_) >= 0) continue;
        pointer = x->getPointerOperand();
        a.width = width_of(x->getType());
      } else if (const auto* x = dyn_cast<StoreInst>(&i)) {
        pointer = x->getPointerOperand();
        a.width = width_of(x->getValueOperand()->getType());
        a.mode = Mode::Write;
      } else if (const auto* x = dyn_cast<AtomicRMWInst>(&i)) {
        pointer = x->getPointerOperand();
        a.width = width_of(x->getType());
        a.mode = Mode::Atomic;
        a.commutes = commutes(*x);
        a.op = atomic_code(*x, a.width);
      } else if (const auto* x = dyn_cast<AtomicCmpXchgInst>(&i)) {
        pointer = x->getPointerOperand();
        a.width = width_of(x->getCompareOperand()->getType());
        a.mode = Mode::Atomic;
      } else if (const auto* x = dyn_cast<MemIntrinsic>(&i)) {
        known &= block_operation(*x);
        continue;
      } else {
        known &= harmless(i);
        continue;
      }
      known &= access(pointer, *i.getParent(), a);
    }
    s_.footprint.known = known;
  }
  uint32_t width_of(Type* t) const { return uint32_t(f_.getParent()->getDataLayout().getTypeStoreSize(t).getFixedValue()); }

  // Records an access; false if nobody knows where it goes.
  bool access(const Value* pointer, const BasicBlock& at, const Access& kind) {
    const std::vector<Address> addresses = symbolic_.addresses(pointer, &at);
    bool known = true;
    for (const Address& x : addresses) {
      if (x.space == Address::Unknown) {
        s_.pointer_from_memory = true;
        known = false;
      }
      if (x.space != Address::Global) continue;
      Access a = kind;
      a.slot = x.slot;
      a.global = x.global;
      a.offset = x.offset;
      a.guard = symbolic_.builder().both(symbolic_.guard(&at), x.guard);
      if (a.guard.kind == Expr::Const && a.guard.c < 0) continue;
      s_.footprint.accesses.push_back(std::move(a));
    }
    return known;
  }
  // llvm.memset and llvm.memcpy of constant length.
  bool block_operation(const MemIntrinsic& m) {
    const auto* n = dyn_cast<ConstantInt>(m.getLength());
    if (!n || n->getZExtValue() > UINT32_MAX) return false;
    if (n->isZero()) return true;
    Access a;
    a.width = uint32_t(n->getZExtValue());
    a.mode = Mode::Write;
    bool known = access(m.getRawDest(), *m.getParent(), a);
    if (const auto* t = dyn_cast<MemTransferInst>(&m)) {
      a.mode = Mode::Read;
      known &= access(t->getRawSource(), *m.getParent(), a);
    }
    return known;
  }
  // No access to global memory other than the ones listed?
  static bool harmless(const Instruction& i) {
    if (!i.mayReadOrWriteMemory() || isa<FenceInst>(i)) return true;
    if (!isa<CallInst>(i)) return false;
    if (intrinsic(i) || is_math_call(i)) return true;
    const StringRef name = callee_name(i);
    if (name.starts_with("gw_rt_")) return true;  // printf arguments are private; the heap has no footprint, and pointers into it are roots nobody knows
    const auto* x = dyn_cast<IntrinsicInst>(&i);
    return x && (x->isAssumeLikeIntrinsic() || x->getIntrinsicID() == Intrinsic::trap);
  }

  void order() {
    bool writes = false, reads = false, all_commute = true, unknown_write = false, ordered = false;
    int op = -1;
    for (const Access& a : s_.footprint.accesses) {
      if (a.mode == Mode::Read) { reads = true; continue; }
      writes = true;
      unknown_write |= a.offset.kind == Expr::Unknown && !a.commutes;
      ordered |= a.mode == Mode::Atomic && !a.commutes;
      all_commute &= a.commutes && (op < 0 || op == a.op);
      op = a.op;
    }
    if (!s_.footprint.known || info_.may_spin || info_.host_visible_effects || unknown_write || ordered) s_.order = ThreadOrder::Visible;
    else if (info_.free_iteration_space() && (!writes || (all_commute && !reads))) s_.order = ThreadOrder::Free;
    else s_.order = ThreadOrder::ByLaunch;
  }

  // ---- loops
  void loops() {
    for (const Loop* l : a_.loops.getLoopsInPreorder()) {
      LoopFacts x;
      x.depth = l->getLoopDepth();
      x.varying_trip = varying_.varying_exit(l);
      bool exact = false;
      const Expr back = symbolic_.backedges(l, &exact);
      if (exact) x.trips = symbolic_.builder().add(back, Expr::constant(1));
      x.pure = true;
      for (const BasicBlock* b : l->blocks()) {
        const bool own = a_.loops.getLoopFor(b) == l;
        for (const Instruction& i : *b) {
          x.pure &= !i.mayReadOrWriteMemory() && !intrinsic(i).convergent;
          if (own) x.body_cost += weight(i);
        }
      }
      // Neighbouring threads whose trip counts are a formula of their ids differ little; those that depend on data differ a lot.
      if (x.varying_trip) x.expected_waste = has_unknown(x.trips) ? 0.5f : 0.1f;
      s_.loops.push_back(std::move(x));

      SmallVector<BasicBlock*, 4> exiting;
      l->getExitingBlocks(exiting);
      for (const BasicBlock* b : exiting) collect_slots(b->getTerminator());
    }
    std::sort(s_.trip_slots.begin(), s_.trip_slots.end());
    s_.trip_slots.erase(std::unique(s_.trip_slots.begin(), s_.trip_slots.end()), s_.trip_slots.end());
  }
  // Integer slots that i is computed from, through memory addresses too.
  void collect_slots(const Instruction* i) {
    SmallVector<const Instruction*, 16> work{i};
    while (!work.empty()) {
      const Instruction* x = work.pop_back_val();
      if (!in_trip_slice_.insert(x).second) continue;
      if (const int s = slot_of(x, f_, info_); s >= 0) {
        const ParamKind k = info_.slots[size_t(s)].kind;
        if (k == ParamKind::Int || k == ParamKind::UInt) s_.trip_slots.push_back(uint16_t(s));
        continue;
      }
      for (const Value* o : x->operands())
        if (const auto* d = dyn_cast<Instruction>(o)) work.push_back(d);
    }
  }

  // ---- cost
  static float weight(const Instruction& i) {
    if (isa<PHINode>(i) || isa<CastInst>(i) || isa<GetElementPtrInst>(i) || isa<AllocaInst>(i) || i.isDebugOrPseudoInst()) return 0;
    switch (i.getOpcode()) {
      case Instruction::FDiv:
      case Instruction::UDiv:
      case Instruction::SDiv:
      case Instruction::URem:
      case Instruction::SRem: return 5;
      case Instruction::FRem: return 20;
      case Instruction::Call: return is_math_call(i) ? 15 : intrinsic(i) && !intrinsic(i).convergent && !i.getType()->isFloatingPointTy() ? 0 : 2;
      default: return 1;
    }
  }
  // Instructions per pass through the body of `loop`, inner loops included; of the whole kernel for null.
  Expr cost(const Loop* loop) {
    double own = 0;
    for (const BasicBlock& b : f_) {
      if (a_.loops.getLoopFor(&b) != loop) continue;
      double w = 0;
      for (const Instruction& i : b) w += weight(i);
      own += w * likelihood(b, loop);
    }
    const ExprBuilder& build = symbolic_.builder();
    Expr sum = Expr::constant(int64_t(own + 0.5));
    for (const Loop* inner : loop ? loop->getSubLoops() : a_.loops.getTopLevelLoops()) {
      bool exact = false;
      const Expr back = symbolic_.backedges(inner, &exact);
      if (!exact) return {};
      const Expr trips = build.min_max(Expr::SMax, {build.add(back, Expr::constant(1)), Expr::constant(0)});
      sum = build.add(std::move(sum), build.mul(trips, cost(inner)));
    }
    return sum;
  }
  // Guess: bounds checks around the whole kernel pass, other branches go both ways equally often.
  double likelihood(const BasicBlock& b, const Loop* loop) const {
    double p = 1;
    const DomTreeNode* n = a_.dom.getNode(&b);
    if (!n) return 0;
    for (; n->getIDom(); n = n->getIDom()) {
      const BasicBlock *x = n->getBlock(), *d = n->getIDom()->getBlock();
      if (a_.loops.getLoopFor(d) != loop || a_.postdom.dominates(x, d) || (loop && x == loop->getHeader())) continue;
      const auto* br = dyn_cast<BranchInst>(d->getTerminator());
      if (!br || !br->isConditional()) { p *= 0.5; continue; }
      const BasicBlock* other = br->getSuccessor(0) == x ? br->getSuccessor(1) : br->getSuccessor(0);
      const bool one_sided = a_.postdom.dominates(other, d);
      if (loop && !loop->contains(other)) continue;  // leaving the loop here is counted by its trips
      if (loop || !one_sided) p *= 0.5;
    }
    return p;
  }

  // ---- facts about single slots and threads
  bool rebasable(int slot) const {
    SmallPtrSet<const Value*, 16> derived;
    SmallVector<const Value*, 16> work;
    for (const Instruction& i : instructions(f_))
      if (slot_of(&i, f_, info_) == slot) { derived.insert(&i); work.push_back(&i); }
    SmallVector<const Instruction*, 8> joins;
    while (!work.empty()) {
      const Value* v = work.pop_back_val();
      for (const Use& u : v->uses()) {
        const auto* i = dyn_cast<Instruction>(u.getUser());
        if (!i) return false;
        bool passes_on = false;
        switch (i->getOpcode()) {
          case Instruction::Load: break;
          case Instruction::Store:
            if (u.getOperandNo() != StoreInst::getPointerOperandIndex()) return false;
            break;
          case Instruction::AtomicRMW:
            if (u.getOperandNo() != AtomicRMWInst::getPointerOperandIndex()) return false;
            break;
          case Instruction::AtomicCmpXchg:
            if (u.getOperandNo() != AtomicCmpXchgInst::getPointerOperandIndex()) return false;
            break;
          case Instruction::IntToPtr:
          case Instruction::PtrToInt:
            passes_on = i->getType()->isPointerTy() || i->getType()->isIntegerTy(64);
            if (!passes_on) return false;
            break;
          case Instruction::GetElementPtr:
            if (u.getOperandNo() != 0) return false;
            for (const Use& index : cast<GetElementPtrInst>(i)->indices())
              if (mentions_address(index)) return false;
            passes_on = true;
            break;
          case Instruction::Add:
            if (mentions_address(i->getOperand(1 - u.getOperandNo()))) return false;
            passes_on = true;
            break;
          case Instruction::PHI:
          case Instruction::Select:
            joins.push_back(i);
            passes_on = true;
            break;
          case Instruction::Call: {
            const auto* m = dyn_cast<MemIntrinsic>(i);
            if (!m || u.getOperandNo() > 1) return false;
            break;
          }
          default: return false;
        }
        if (passes_on && derived.insert(i).second) work.push_back(i);
      }
    }
    // Where paths join, all of them must bring this pointer.
    return std::all_of(joins.begin(), joins.end(), [&](const Instruction* i) {
      if (const auto* s = dyn_cast<SelectInst>(i)) return derived.contains(s->getTrueValue()) && derived.contains(s->getFalseValue());
      const auto* p = cast<PHINode>(i);
      return std::all_of(p->incoming_values().begin(), p->incoming_values().end(), [&](const Use& u) { return derived.contains(u.get()); });
    });
  }
  // Is v computed from an address (not counting addresses that something was loaded from)?
  bool mentions_address(const Value* v) const {
    SmallPtrSet<const Value*, 16> seen;
    SmallVector<const Value*, 16> work{v};
    while (!work.empty()) {
      const Value* x = work.pop_back_val();
      if (!seen.insert(x).second) continue;
      if (x->getType()->isPointerTy()) return true;
      const auto* i = dyn_cast<Instruction>(x);
      if (!i) {
        if (isa<ConstantExpr>(x)) return true;
        continue;
      }
      if (const int s = slot_of(i, f_, info_); s >= 0) {
        if (info_.slots[size_t(s)].kind == ParamKind::Pointer) return true;
        continue;
      }
      if (isa<LoadInst>(i) || isa<CallInst>(i) || isa<AtomicRMWInst>(i) || isa<ExtractValueInst>(i)) continue;
      work.append(i->op_begin(), i->op_end());
    }
    return false;
  }

  // Is there a path from a store to global memory to a load of it? Different slots may point to the same memory, so any store counts.
  bool reads_own_writes() {
    const auto global = [&](const Value* pointer, const BasicBlock* at) {
      const std::vector<Address> x = symbolic_.addresses(pointer, at);
      return x.empty() || std::any_of(x.begin(), x.end(), [](const Address& a) { return a.space == Address::Global || a.space == Address::Unknown; });
    };
    SmallPtrSet<const BasicBlock*, 16> after;  // blocks that can run after a store in another block, or in themselves
    SmallVector<const BasicBlock*, 16> work;
    SmallPtrSet<const Instruction*, 16> loads;
    for (const BasicBlock& b : f_) {
      bool stored = false;
      for (const Instruction& i : b) {
        const bool atomic = isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i);
        if (const auto* l = dyn_cast<LoadInst>(&i); (l && slot_of(l, f_, info_) < 0) || atomic) {
          if (!global(getLoadStorePointerOperand(&i) ? getLoadStorePointerOperand(&i) : i.getOperand(0), &b)) continue;
          if (stored) return true;
          loads.insert(&i);
        }
        if (atomic) stored = true;
        if (const auto* s = dyn_cast<StoreInst>(&i)) stored |= global(s->getPointerOperand(), &b);
        if (isa<MemIntrinsic>(i) || (isa<CallInst>(i) && !harmless(i))) return true;
      }
      if (stored) work.append(succ_begin(&b), succ_end(&b));
    }
    while (!work.empty()) {
      const BasicBlock* b = work.pop_back_val();
      if (after.insert(b).second) work.append(succ_begin(b), succ_end(b));
    }
    return std::any_of(loads.begin(), loads.end(), [&](const Instruction* l) { return after.contains(l->getParent()); });
  }

  Function& f_;
  const KernelInfo& info_;
  Analyses a_;
  Symbolic symbolic_;
  Varying varying_;
  KernelSummary s_;
  SmallPtrSet<const Instruction*, 16> in_trip_slice_;
};

}  // namespace

KernelSummary summarise(const Function& f, const KernelInfo& info) { return Summariser(f, info).run(); }

// ---- encoding -------------------------------------------------------------------------------------------------------------------------------

namespace {
constexpr int64_t kFormat = 1;
int64_t bits_of(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
float float_of(int64_t v) { const uint32_t u = uint32_t(v); float f; std::memcpy(&f, &u, 4); return f; }
}  // namespace

void encode(const KernelSummary& s, std::vector<int64_t>* out) {
  out->push_back(kFormat);
  encode(s.footprint, out);
  encode(s.cost, out);
  out->insert(out->end(), {int64_t(s.order), int64_t(s.instructions), int64_t(s.loads), int64_t(s.stores), int64_t(s.fp_ops), int64_t(s.math_calls),
                           int64_t(s.irreducible) | int64_t(s.reads_own_writes) << 1 | int64_t(s.pointer_from_memory) << 2});
  out->push_back(int64_t(s.loops.size()));
  for (const LoopFacts& l : s.loops) {
    out->insert(out->end(), {int64_t(l.depth), int64_t(l.varying_trip) | int64_t(l.pure) << 1, bits_of(l.body_cost), bits_of(l.expected_waste)});
    encode(l.trips, out);
  }
  out->push_back(int64_t(s.rebasable.size()));
  out->insert(out->end(), s.rebasable.begin(), s.rebasable.end());
  out->push_back(int64_t(s.trip_slots.size()));
  out->insert(out->end(), s.trip_slots.begin(), s.trip_slots.end());
}

bool decode(const int64_t** p, const int64_t* end, KernelSummary* out) {
  *out = {};
  const auto take = [&](int64_t* v) {
    if (*p == end) return false;
    *v = *(*p)++;
    return true;
  };
  const auto count = [&](int64_t* n) { return take(n) && *n >= 0 && *n <= end - *p; };
  int64_t v[7], n;
  if (!take(&v[0]) || v[0] != kFormat || !decode(p, end, &out->footprint) || !decode(p, end, &out->cost)) return false;
  for (int64_t& x : v)
    if (!take(&x)) return false;
  if (v[0] < 0 || v[0] > int64_t(ThreadOrder::Visible)) return false;
  out->order = ThreadOrder(v[0]);
  out->instructions = uint32_t(v[1]);
  out->loads = uint32_t(v[2]);
  out->stores = uint32_t(v[3]);
  out->fp_ops = uint32_t(v[4]);
  out->math_calls = uint32_t(v[5]);
  out->irreducible = v[6] & 1;
  out->reads_own_writes = v[6] & 2;
  out->pointer_from_memory = v[6] & 4;
  if (!count(&n)) return false;
  for (int64_t i = 0; i < n; i++) {
    LoopFacts l;
    for (int j = 0; j < 4; j++)
      if (!take(&v[j])) return false;
    l.depth = uint32_t(v[0]);
    l.varying_trip = v[1] & 1;
    l.pure = v[1] & 2;
    l.body_cost = float_of(v[2]);
    l.expected_waste = float_of(v[3]);
    if (!decode(p, end, &l.trips)) return false;
    out->loops.push_back(std::move(l));
  }
  if (!count(&n)) return false;
  for (int64_t i = 0; i < n; i++) out->rebasable.push_back((*p)[i] != 0);
  *p += n;
  if (!count(&n)) return false;
  for (int64_t i = 0; i < n; i++) out->trip_slots.push_back(uint16_t((*p)[i]));
  *p += n;
  return true;
}

}  // namespace gw::analysis
