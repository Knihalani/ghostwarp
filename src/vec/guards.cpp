#include "vec/guards.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>

#include "vec/linear_index.h"
#include "vec/prepare.h"
#include "vec/tile.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace gw::vec {
namespace {

bool just_returns(const BasicBlock* bb) { return isa<ReturnInst>(bb->front()); }

// Can the block be left out for a thread that turns out to have nothing to do?
bool no_effects(const BasicBlock& bb) {
  for (const Instruction& i : bb) {
    const TileOpInfo op = tile_op(i);
    if (op.op == TileOp::Clip || op.op == TileOp::Rows || op.op == TileOp::Gid || isa<AllocaInst>(i)) continue;
    if (i.mayHaveSideEffects()) return false;
  }
  return true;
}

// gid.axis + offset, with an offset that cannot make it wrap as a signed number.
struct Position { int axis = -1; int64_t offset = 0; };
Position position_of(Value* v) {
  Position p;
  const APInt* c;
  Value* x = v;
  if (match(v, m_ZExtOrSExt(m_Value(x)))) v = x;
  if (match(v, m_Add(m_Value(x), m_APInt(c)))) {
    if (!c->isNonPositive() || c->getBitWidth() > 64) return p;  // gid is in [0, 2^31)
    p.offset = c->getSExtValue();
    v = x;
    if (match(v, m_ZExtOrSExt(m_Value(x)))) v = x;
  }
  if (auto* i = dyn_cast<Instruction>(v); i && tile_op(*i).op == TileOp::Gid) p.axis = tile_op(*i).axis;
  return p;
}

class Clipper {
 public:
  explicit Clipper(Function& f) : f_(f), b_(f.getContext()) {}

  void run() {
    BasicBlock* bb = &f_.getEntryBlock();
    for (Instruction& i : *bb) {
      if (tile_op(i).op == TileOp::Clip && cast<CallInst>(i).arg_size() == 2) hole_[cast<ConstantInt>(cast<CallInst>(i).getArgOperand(0))->getZExtValue()] = true;
    }
    for (int steps = 0; steps < 64; steps++) {
      if (!no_effects(*bb)) return;
      auto* br = dyn_cast<BranchInst>(bb->getTerminator());
      if (!br) return;
      BasicBlock* next = br->getSuccessor(0);
      if (br->isConditional()) {
        const bool leaves_if_true = just_returns(br->getSuccessor(0));
        if (!leaves_if_true && !just_returns(br->getSuccessor(1))) return;
        next = br->getSuccessor(leaves_if_true ? 1 : 0);
        b_.SetInsertPoint(br);
        Value* stay = take(br->getCondition(), !leaves_if_true);
        if (match(stay, m_One())) {
          br->getSuccessor(leaves_if_true ? 0 : 1)->removePredecessor(bb);
          BranchInst::Create(next, br);
          br->eraseFromParent();
        } else {
          // The part that could not be taken out stays; `stay` is true for threads that go on.
          br->setCondition(leaves_if_true ? b_.CreateNot(stay) : stay);
          return;
        }
      }
      if (!next->getSinglePredecessor() || next == bb) return;
      bb = next;
    }
  }

 private:
  // Clips by the condition `v == wanted`. Returns what is left to test, true if nothing is.
  Value* take(Value* v, bool wanted) {
    Value *x, *y;
    if (match(v, m_Not(m_Value(x)))) return take(x, !wanted);
    const bool both = wanted ? match(v, m_LogicalAnd(m_Value(x), m_Value(y))) : match(v, m_LogicalOr(m_Value(x), m_Value(y)));
    if (both) {
      Value *p = take(x, wanted), *q = take(y, wanted);
      return b_.CreateLogicalAnd(p, q);
    }
    if (auto* c = dyn_cast<ICmpInst>(v); c && compare(c->getOperand(0), c->getOperand(1), wanted ? c->getPredicate() : c->getInversePredicate())) return b_.getTrue();
    return wanted ? v : b_.CreateNot(v);
  }

  bool compare(Value* x, Value* y, ICmpInst::Predicate pred) {
    Position p = position_of(x);
    if (p.axis < 0) std::swap(x, y), pred = ICmpInst::getSwappedPredicate(pred), p = position_of(x);
    if (p.axis < 0 || !launch_invariant(y) || y->getType()->getIntegerBitWidth() > 64) return false;
    // A zero-extended gid + c is not the signed number any more.
    if (p.offset && match(x, m_ZExt(m_Value()))) return false;
    Type* i64 = b_.getInt64Ty();
    Value *none = b_.getInt64(0), *all = b_.getInt64(int64_t(1) << 62);
    const bool narrow = y->getType()->getIntegerBitWidth() < 64;
    Value* k = nullptr;
    auto shifted = [&](Value* v, int64_t by) { return b_.CreateAdd(v, b_.getInt64(uint64_t(by))); };
    if (ICmpInst::isSigned(pred)) {
      k = b_.CreateSExt(y, i64);
      if (!narrow) k = clamp(k);
      switch (pred) {
        case ICmpInst::ICMP_SLT: return clip(p.axis, none, shifted(k, -p.offset));
        case ICmpInst::ICMP_SLE: return clip(p.axis, none, shifted(k, 1 - p.offset));
        case ICmpInst::ICMP_SGT: return clip(p.axis, shifted(k, 1 - p.offset), all);
        case ICmpInst::ICMP_SGE: return clip(p.axis, shifted(k, -p.offset), all);
        default: return false;
      }
    }
    if (ICmpInst::isEquality(pred)) {
      if (p.offset) return false;
      if (const auto* c = dyn_cast<ConstantInt>(y)) {
        if (!c->isZero()) return false;
        return pred == ICmpInst::ICMP_EQ ? clip(p.axis, none, b_.getInt64(1)) : clip(p.axis, b_.getInt64(1), all);
      }
      // As a signed number: a negative one equals no gid, whichever way it was extended.
      k = b_.CreateSExt(y, i64);
      if (pred == ICmpInst::ICMP_EQ) {
        if (!narrow) k = clamp(k);
        return clip(p.axis, k, shifted(k, 1));
      }
      if (hole_[p.axis]) return false;
      hole_[p.axis] = true;
      make({b_.getInt32(p.axis), k});
      return true;
    }
    // Unsigned: gid + offset < k also excludes negative sums, which wrap to the far end.
    if (!narrow) return false;
    k = b_.CreateZExt(y, i64);
    Value* first = b_.getInt64(uint64_t(-p.offset));
    switch (pred) {
      case ICmpInst::ICMP_ULT: return clip(p.axis, first, shifted(k, -p.offset));
      case ICmpInst::ICMP_ULE:
        if (p.offset) return false;  // k == 2^32 - 1 admits everything
        return clip(p.axis, first, shifted(k, 1));
      case ICmpInst::ICMP_UGT: return !p.offset && clip(p.axis, shifted(k, 1), all);
      case ICmpInst::ICMP_UGE: return !p.offset && clip(p.axis, k, all);
      default: return false;
    }
  }
  // Keeps sums with small numbers from overflowing; no gid is near.
  Value* clamp(Value* k) {
    k = b_.CreateBinaryIntrinsic(Intrinsic::smin, k, b_.getInt64(int64_t(1) << 40));
    return b_.CreateBinaryIntrinsic(Intrinsic::smax, k, b_.getInt64(-(int64_t(1) << 40)));
  }
  bool clip(int axis, Value* lo, Value* hi) { make({b_.getInt32(axis), lo, hi}); return true; }
  void make(ArrayRef<Value*> args) { b_.CreateCall(declare_tile_op(*f_.getParent(), TileOp::Clip), args); }

  Function& f_;
  Builder b_;
  bool hole_[kLinearAxis + 1] = {};  // by axis
};

}  // namespace

void clip_guards(Function& f) { Clipper(f).run(); }

}  // namespace gw::vec
