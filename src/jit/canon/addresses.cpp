// addresses.cpp - makes the root of every address visible. See canon.h.
//
// PTX computes addresses in 64-bit integer registers: inttoptr(add(add(param, 4*i), 8)). Nobody downstream can tell which of the summands is the pointer. This
// pass decides it once, for all integer values at the same time, with a data-flow analysis: every value either has a root (the pointer it was computed from) or is a
// plain number. Then each address becomes gep(root, offset). Loops that advance a pointer (p = phi(base, p + 4)) turn into loops that advance an offset.
//
// If two summands could both be the pointer, there is no root, and the address stays as it is. Everything downstream treats that as "could be anywhere".
#include <llvm/ADT/MapVector.h>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/Analysis/Utils/Local.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Operator.h>
#include <llvm/Transforms/Utils/Local.h>

#include "jit/canon/canon.h"

namespace gw::jit::canon {
using namespace llvm;

namespace {

// How sure we are that a value is an address, not a number. In a sum the higher rank is the pointer.
enum Rank : uint8_t {
  kNumber = 0,
  kCounter = 1,       // a 64-bit slot that is also multiplied, truncated or compared with sign: more likely a size
  kLoaded = 2,        // a 64-bit value loaded from memory
  kSlot = 3,          // a 64-bit slot
  kPointerSlot = 4,   // a slot that the producer calls a pointer, or that is the only candidate of another address
  kPointer = 5,       // ptrtoint of something
};
struct Origin {
  Rank rank = kNumber;
  Value* root = nullptr;  // pointer-typed, or an i64 that is used as a pointer
  bool operator==(const Origin&) const = default;
};

Value* strip_geps(Value* p) {
  while (auto* g = dyn_cast<GEPOperator>(p)) p = g->getPointerOperand();
  return p;
}

bool clears_low_bits(const Value* mask) {
  const auto* c = dyn_cast<ConstantInt>(mask);
  return c && c->getValue().isNegatedPowerOf2();
}

class Rebuilder {
 public:
  Rebuilder(Function& f, const KernelInfo& info) : f_(f), info_(info), dl_(f.getParent()->getDataLayout()) {}

  bool run() {
    ReversePostOrderTraversal<Function*> order(&f_);
    bool any = false;
    for (BasicBlock* b : order) {
      for (Instruction& i : *b) {
        any |= isa<IntToPtrInst>(i);
        if (i.getType()->isIntegerTy(64)) values_.push_back(&i);
      }
    }
    if (!any) return false;
    solve();
    // A slot that is the only candidate somewhere is a pointer everywhere. That may settle sums with two candidates.
    if (ambiguous_ && promote_unique_candidates()) solve();
    return rewrite();
  }

 private:
  // --- analysis
  Origin of(Value* v) {
    if (isa<Constant>(v)) return of_constant(cast<Constant>(v));
    auto it = origin_.find(v);
    return it == origin_.end() ? Origin{} : it->second;
  }
  bool known(Value* v) { return isa<Constant>(v) || !isa<Instruction>(v) || origin_.count(v); }

  Origin of_constant(Constant* c) {
    auto* e = dyn_cast<ConstantExpr>(c);
    if (!e) return {};
    if (e->getOpcode() == Instruction::PtrToInt) return of_pointer(e->getOperand(0));
    if (e->getOpcode() == Instruction::Add) return sum(of_constant(e->getOperand(0)), of_constant(e->getOperand(1)));
    return {};
  }
  Origin of_pointer(Value* p) {
    p = strip_geps(p);
    if (auto* c = dyn_cast<IntToPtrInst>(p)) return of(c->getOperand(0));
    return isa<ConstantPointerNull>(p) ? Origin{} : Origin{kPointer, p};
  }
  Origin of_load(LoadInst* l) {
    if (!is_slot(l)) return {kLoaded, l};
    if (pointers_.count(l) || declared_pointer(l)) return {kPointerSlot, l};
    return {looks_like_a_number(l) ? kCounter : kSlot, l};
  }
  static Origin sum(Origin a, Origin b) { return a.rank > b.rank ? a : b.rank > a.rank ? b : Origin{}; }

  bool is_slot(const LoadInst* l) const {
    const Value* base = strip_geps(const_cast<Value*>(l->getPointerOperand()));
    return base == f_.getArg(0) || l->hasMetadata(f_.getContext().getMDKindID(StringRef(ir::kConstMD.data(), ir::kConstMD.size())));
  }
  bool declared_pointer(const LoadInst* l) const {
    APInt offset(64, 0);
    if (l->getPointerOperand()->stripAndAccumulateConstantOffsets(dl_, offset, true) != f_.getArg(0)) return false;
    return any_of(info_.params, [&](const ParamInfo& p) { return p.kind == ParamKind::Pointer && p.offset == offset.getZExtValue(); });
  }
  static bool looks_like_a_number(const LoadInst* l) {
    return any_of(l->users(), [](const User* u) {
      const auto* i = dyn_cast<Instruction>(u);
      if (!i) return false;
      switch (i->getOpcode()) {
        case Instruction::Mul: case Instruction::Shl: case Instruction::UDiv: case Instruction::SDiv: case Instruction::URem: case Instruction::SRem:
        case Instruction::Trunc: case Instruction::SIToFP: case Instruction::UIToFP: return true;
        case Instruction::ICmp: return cast<ICmpInst>(i)->isSigned();
        default: return false;
      }
    });
  }

  // Values that a phi or select may have. The same root on all ways: that root. Different ones: the phi is a root of its own.
  Origin merge(Instruction* i, ArrayRef<Value*> ways) {
    Origin r;
    bool first = true, mixed = false, number = false;
    Rank least = kPointer;
    for (Value* w : ways) {
      if (w == i || !known(w)) continue;  // a value that the loop has yet to define: optimistic, checked in the next round
      const Origin o = of(w);
      if (o.rank == kNumber) { number = true; continue; }
      least = std::min(least, o.rank);
      if (first) { r = o; first = false; }
      else if (r.root != o.root) mixed = true;
    }
    if (first) return {};
    if (mixed || number) return {least, i};
    return {least, r.root};
  }

  Origin transfer(Instruction* i) {
    switch (i->getOpcode()) {
      case Instruction::Load: return of_load(cast<LoadInst>(i));
      case Instruction::PtrToInt: return of_pointer(i->getOperand(0));
      case Instruction::Add: {
        const Origin a = of(i->getOperand(0)), b = of(i->getOperand(1));
        ambiguous_ |= a.rank == b.rank && a.rank != kNumber;
        return sum(a, b);
      }
      case Instruction::Or:
        return cast<PossiblyDisjointInst>(i)->isDisjoint() ? sum(of(i->getOperand(0)), of(i->getOperand(1))) : Origin{};
      case Instruction::Sub: return of(i->getOperand(1)).rank == kNumber ? of(i->getOperand(0)) : Origin{};
      case Instruction::And: return clears_low_bits(i->getOperand(1)) ? of(i->getOperand(0)) : Origin{};
      case Instruction::Freeze: return of(i->getOperand(0));
      case Instruction::Select: return merge(i, {i->getOperand(1), i->getOperand(2)});
      case Instruction::PHI: {
        SmallVector<Value*, 4> ways(cast<PHINode>(i)->incoming_values());
        return merge(i, ways);
      }
      default: return {};
    }
  }

  void solve() {
    origin_.clear();
    ambiguous_ = false;
    // Phis only ever move from "one root" to "a root of its own", so this ends after a few rounds; the bound is a safety net.
    for (int round = 0; round < 50; round++) {
      bool changed = false;
      for (Instruction* i : values_) {
        const Origin o = transfer(i);
        auto [it, fresh] = origin_.try_emplace(i, o);
        if (!fresh && it->second == o) continue;
        // Once a phi is a root of its own it stays one.
        if (!fresh && it->second.root == i) continue;
        it->second = o;
        changed = true;
      }
      if (!changed) return;
    }
    origin_.clear();  // did not settle: no roots, nothing is rewritten
  }

  bool promote_unique_candidates() {
    bool any = false;
    for (Instruction& i : instructions(f_)) {
      auto* p = dyn_cast<IntToPtrInst>(&i);
      if (!p) continue;
      const Origin o = of(p->getOperand(0));
      if (o.rank == kCounter || o.rank == kSlot) any |= pointers_.insert(o.root).second;
    }
    return any;
  }

  // --- rewriting
  // v - root(v), as an integer.
  Value* offset(Value* v) {
    Value* const root = of(v).root;
    Type* i64 = Type::getInt64Ty(f_.getContext());
    if (v == root) return ConstantInt::get(i64, 0);
    if (auto it = offset_.find(v); it != offset_.end()) return it->second;
    if (auto* c = dyn_cast<Constant>(v)) {
      auto* e = cast<ConstantExpr>(c);
      if (e->getOpcode() == Instruction::Add) {
        const bool left = of(e->getOperand(0)).rank != kNumber;
        return ConstantExpr::getAdd(cast<Constant>(offset(e->getOperand(!left))), e->getOperand(left));
      }
      return offset_of_pointer(e->getOperand(0), &*f_.getEntryBlock().getFirstInsertionPt());
    }
    auto* i = cast<Instruction>(v);
    if (auto* p = dyn_cast<PHINode>(i)) {
      auto* n = PHINode::Create(i64, p->getNumIncomingValues(), "", p);
      offset_[v] = n;  // before the incoming values: they may lead back here
      for (unsigned k = 0; k < p->getNumIncomingValues(); k++) n->addIncoming(offset(p->getIncomingValue(k)), p->getIncomingBlock(k));
      return n;
    }
    IRBuilder<> b(i);
    Value* r = nullptr;
    switch (i->getOpcode()) {
      case Instruction::Add: case Instruction::Or: {
        const bool left = of(i->getOperand(0)).root == root && of(i->getOperand(0)).rank > of(i->getOperand(1)).rank;
        r = b.CreateAdd(offset(i->getOperand(!left)), i->getOperand(left));
        break;
      }
      case Instruction::Sub: r = b.CreateSub(offset(i->getOperand(0)), i->getOperand(1)); break;
      case Instruction::Freeze: r = b.CreateFreeze(offset(i->getOperand(0))); break;
      case Instruction::Select: r = b.CreateSelect(i->getOperand(0), offset(i->getOperand(1)), offset(i->getOperand(2))); break;
      case Instruction::PtrToInt: r = offset_of_pointer(i->getOperand(0), i); break;
      default: {  // And: no structure to keep
        b.SetInsertPoint(i->getNextNode());
        r = b.CreateSub(i, root->getType()->isPointerTy() ? b.CreatePtrToInt(root, i64) : root);
      }
    }
    return offset_[v] = r;
  }
  Value* offset_of_pointer(Value* p, Instruction* at) {
    IRBuilder<> b(at);
    Value* total = b.getInt64(0);
    while (auto* g = dyn_cast<GEPOperator>(p)) {
      total = b.CreateAdd(total, emitGEPOffset(&b, dl_, g));
      p = g->getPointerOperand();
    }
    if (auto* c = dyn_cast<IntToPtrInst>(p)) total = b.CreateAdd(offset(c->getOperand(0)), total);
    return total;
  }

  bool rewrite() {
    SmallVector<Instruction*, 32> addresses, others;
    for (Instruction& i : instructions(f_)) {
      if (isa<IntToPtrInst>(i)) addresses.push_back(&i);
      else if (isa<ICmpInst, CallInst>(i)) others.push_back(&i);
    }
    SmallVector<WeakTrackingVH, 16> dead;
    auto replace = [&](Instruction* i, Value* v) {
      if (!v) return;
      i->replaceAllUsesWith(v);
      dead.push_back(i);
    };
    for (Instruction* i : addresses) replace(i, rebuilt(cast<IntToPtrInst>(i)));
    for (Instruction* i : others) replace(i, isa<ICmpInst>(i) ? compared(cast<ICmpInst>(i)) : classified(i));
    const bool changed = !dead.empty();
    RecursivelyDeleteTriviallyDeadInstructionsPermissive(dead);
    return changed;
  }
  Value* rebuilt(IntToPtrInst* p) {
    Value* v = p->getOperand(0);
    if (!v->getType()->isIntegerTy(64)) return nullptr;
    const Origin o = of(v);
    if (o.rank == kNumber || o.root == v) return nullptr;
    Value* off = offset(v);
    IRBuilder<> b(p);
    Value* root = o.root->getType()->isPointerTy() ? o.root : b.CreateIntToPtr(o.root, b.getPtrTy());
    return b.CreateGEP(b.getInt8Ty(), root, off);
  }
  // Loops over pointers end with p == end. If the addresses use offsets now, comparing offsets as well frees the loop from the pointer. Only equality is independent
  // of wrap-around.
  Value* compared(ICmpInst* c) {
    Value *l = c->getOperand(0), *r = c->getOperand(1);
    if (!c->isEquality() || !l->getType()->isIntegerTy(64)) return nullptr;
    const Origin a = of(l), b = of(r);
    if (a.rank == kNumber || a.root != b.root || !(offset_.count(l) || offset_.count(r))) return nullptr;
    IRBuilder<> at(c);
    return at.CreateICmp(c->getPredicate(), offset(l), offset(r));
  }
  // gw.isspace.* of an address with a known root.
  Value* classified(Instruction* i) {
    const ir::Intr id = intrinsic_of(*i).id;
    if (id < ir::Intr::IsShared || id > ir::Intr::IsGlobal) return nullptr;
    const Origin o = of(cast<CallInst>(i)->getArgOperand(0));
    ir::Intr space;
    if (o.rank < kSlot) return nullptr;
    if (isa<AllocaInst>(o.root)) space = ir::Intr::IsLocal;
    else if (o.root == f_.getArg(1)) space = ir::Intr::IsShared;
    else if (isa<GlobalVariable, LoadInst>(o.root)) space = ir::Intr::IsGlobal;  // the host can only pass global addresses
    else return nullptr;
    return ConstantInt::getBool(f_.getContext(), id == space);
  }

  Function& f_;
  const KernelInfo& info_;
  const DataLayout& dl_;
  SmallVector<Instruction*, 64> values_;      // all 64-bit integers, definitions before uses except around loops
  DenseMap<Value*, Origin> origin_;
  DenseMap<Value*, Value*> offset_;
  SmallPtrSet<Value*, 8> pointers_;           // slots proven to be pointers by other addresses
  bool ambiguous_ = false;
};

}  // namespace

bool rebuild_addresses(Function& f, const KernelInfo& info) {
  if (f.arg_size() != 2) return false;  // a device function: only recursive ones are left, and they stay as they are
  return Rebuilder(f, info).run();
}

const Value* address_root(const Value* p) {
  for (int steps = 0; steps < 1000; steps++) {
    if (const auto* g = dyn_cast<GEPOperator>(p)) { p = g->getPointerOperand(); continue; }
    if (const auto* o = dyn_cast<Operator>(p); o && (o->getOpcode() == Instruction::IntToPtr || o->getOpcode() == Instruction::PtrToInt)) {
      p = o->getOperand(0);
      continue;
    }
    return p;
  }
  return p;
}

}  // namespace gw::jit::canon
