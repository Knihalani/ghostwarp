#include "vec/shape.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/IR/ConstantRange.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/GetElementPtrTypeIterator.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>


using namespace llvm;

namespace gw::vec {
namespace {

using ir::Intr;
constexpr int64_t kMaxStride = 1 << 20;  // larger ones do not matter for code, and products stay far away from overflow

constexpr int kMostChanges = 16;

Shape strided(int64_t stride, bool rows) {
  if (stride == 0) return {Shape::Uniform, rows, 0};
  if (stride > kMaxStride || stride < -kMaxStride) return Shape::var();
  return {Shape::Strided, rows, stride};
}

const ConstantInt* constant(const Value* v) { return dyn_cast<ConstantInt>(v); }

// Values that `v` can have in any lane of a tile, active or not, as far as positions and constants tell; nothing is taken from flags such as nsw, which hold
// only where the instruction is executed.
ConstantRange range_in_all_lanes(const Value* v, int depth = 0) {
  const unsigned bits = v->getType()->getIntegerBitWidth();
  const ConstantRange full = ConstantRange::getFull(bits);
  if (const auto* c = constant(v)) return ConstantRange(c->getValue());
  const auto* i = dyn_cast<Instruction>(v);
  if (!i || depth > 6 || bits != 32) return full;
  const ir::IntrInfo what = intrinsic(*i);
  if (is_position(what.id) || tile_op(*i).op == TileOp::Gid || tile_op(*i).op == TileOp::Thread) {
    if (const MDNode* md = i->getMetadata(LLVMContext::MD_range)) {
      const ConstantRange r = getConstantRangeFromMetadata(*md);
      const APInt last = r.getUnsignedMax() + 4096;  // lanes behind the end of the grid
      return last.isNegative() ? full : ConstantRange(r.getUnsignedMin(), last);
    }
    return full;
  }
  const auto* o = dyn_cast<BinaryOperator>(i);
  if (!o || (o->getOpcode() != Instruction::Add && o->getOpcode() != Instruction::Sub && o->getOpcode() != Instruction::Mul &&
             o->getOpcode() != Instruction::Shl)) return full;
  const ConstantRange x = range_in_all_lanes(o->getOperand(0), depth + 1), y = range_in_all_lanes(o->getOperand(1), depth + 1);
  if (x.isFullSet() || y.isFullSet()) return full;
  if (o->getOpcode() == Instruction::Shl && y.getUnsignedMax().uge(32)) return full;
  // Without overflow in 128 bits, and the result fits into 32 bits signed: then nothing wrapped.
  const ConstantRange wide = x.signExtend(128).binaryOp(o->getOpcode(), o->getOpcode() == Instruction::Shl ? y.zeroExtend(128) : y.signExtend(128));
  if (wide.getSignedMin().slt(APInt::getSignedMinValue(32).sext(128)) || wide.getSignedMax().sgt(APInt::getSignedMaxValue(32).sext(128))) return full;
  return wide.truncate(32);
}

}  // namespace

Shape join(Shape a, Shape b) {
  if (a.kind != b.kind || a.stride != b.stride) return Shape::var();
  a.rows |= b.rows;
  return a;
}

ExtendFrom extend_from(const Instruction& ext, int64_t stride) {
  const bool is_signed = isa<SExtInst>(ext);
  return (stride > 0) == is_signed ? ExtendFrom::FirstLane : ExtendFrom::LastLane;
}

bool address_use(const Use& u, int depth) {
  const auto* i = cast<Instruction>(u.getUser());
  if (isa<LoadInst>(i)) return true;
  if (isa<StoreInst>(i)) return u.getOperandNo() == StoreInst::getPointerOperandIndex();
  if (isa<AtomicRMWInst>(i)) return u.getOperandNo() == AtomicRMWInst::getPointerOperandIndex();
  if (isa<AtomicCmpXchgInst>(i)) return u.getOperandNo() == AtomicCmpXchgInst::getPointerOperandIndex();
  switch (i->getOpcode()) {
    case Instruction::Add: case Instruction::Sub: case Instruction::Mul: case Instruction::Shl:
    case Instruction::GetElementPtr: case Instruction::IntToPtr: case Instruction::PtrToInt: break;
    case Instruction::Or: if (cast<PossiblyDisjointInst>(i)->isDisjoint()) break; return false;
    default: return false;
  }
  if (depth > 6 || i->use_empty()) return false;
  return all_of(i->uses(), [&](const Use& v) { return address_use(v, depth + 1); });
}

ShapeAnalysis::ShapeAnalysis(Function& f, const TileConfig& config, const SuspendPlan* slots)
    : f_(f), config_(config), slots_(slots), dom_(f), loops_(dom_) {
  ReversePostOrderTraversal<const Function*> rpo(&f);
  for (const BasicBlock* bb : rpo) order_[bb] = blocks_.size(), blocks_.push_back(bb);
  // Optimistic: everything is uniform until shown otherwise. Usually shapes only go down, but strides can cancel each other out; the limit makes sure that this ends.
  do {
    changed_ = false;
    for (const BasicBlock* bb : blocks_) {
      for (const Instruction& i : *bb) {
        if (i.getType()->isVoidTy()) continue;
        Shape s = transfer(i);
        Shape& old = shape_[&i];
        if (old == s) continue;
        if (++changes_[&i] > kMostChanges) s = Shape::var();
        if (!(old == s)) old = s, changed_ = true;
      }
      const auto* br = dyn_cast<BranchInst>(bb->getTerminator());
      if (br && br->isConditional() && !divergent(bb) && !of(br->getCondition()).uniform()) branch_diverges(bb);
    }
  } while (changed_);
}

Shape ShapeAnalysis::of(const Value* v) const {
  const auto* i = dyn_cast<Instruction>(v);
  if (!i) return {};
  auto it = shape_.find(i);
  return it == shape_.end() ? Shape{} : it->second;
}

Shape ShapeAnalysis::extend(const Instruction& ext, Shape s) const {
  if (s.kind != Shape::Strided) return s;
  if (ext.getOperand(0)->getType()->getIntegerBitWidth() != 32) return Shape::var();
  const ConstantRange r = range_in_all_lanes(ext.getOperand(0));
  const bool exact = !r.isFullSet() && (isa<SExtInst>(ext) || r.getSignedMin().isNonNegative());
  if (exact || all_of(ext.uses(), [](const Use& u) { return address_use(u); })) return s;
  return Shape::var();
}

Shape ShapeAnalysis::transfer(const Instruction& i) const {
  if (const auto* phi = dyn_cast<PHINode>(&i)) {
    if (join_.contains(phi->getParent())) return Shape::var();
    Shape s;
    bool first = true;
    for (const Use& u : phi->incoming_values()) {
      if (u == phi || isa<UndefValue>(u)) continue;
      const Shape in = of(u);
      s = first ? in : join(s, in);
      first = false;
    }
    return s;
  }
  if (const auto* c = dyn_cast<CallInst>(&i)) return call(*c);
  if (isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i)) return config_.threads() == 1 ? Shape{} : Shape::var();
  if (isa<ExtractValueInst>(i)) return of(i.getOperand(0));

  bool rows = false, uniform = true;
  for (const Value* o : i.operands()) {
    const Shape s = of(o);
    rows |= s.rows;
    uniform &= s.kind == Shape::Uniform;
  }
  if (uniform) return {Shape::Uniform, rows, 0};
  auto op = [&](unsigned n) { return of(i.getOperand(n)); };
  auto linear = [&] { return !op(0).varying() && !op(1).varying(); };
  switch (i.getOpcode()) {
    case Instruction::Add: if (linear()) return strided(op(0).stride + op(1).stride, rows); break;
    case Instruction::Sub: if (linear()) return strided(op(0).stride - op(1).stride, rows); break;
    case Instruction::Or: if (linear() && cast<PossiblyDisjointInst>(i).isDisjoint()) return strided(op(0).stride + op(1).stride, rows); break;
    case Instruction::Mul:
      for (int k : {0, 1}) {
        const auto* c = constant(i.getOperand(k));
        if (c && c->getValue().isSignedIntN(24) && !op(1 - k).varying()) return strided(op(1 - k).stride * c->getSExtValue(), rows);
      }
      break;
    case Instruction::Shl:
      if (const auto* c = constant(i.getOperand(1)); c && c->getZExtValue() < 24 && !op(0).varying()) return strided(op(0).stride << c->getZExtValue(), rows);
      break;
    case Instruction::GetElementPtr: {
      const auto& gep = cast<GetElementPtrInst>(i);
      const DataLayout& dl = f_.getParent()->getDataLayout();
      int64_t stride = op(0).stride;
      if (op(0).varying()) break;
      for (auto t = gep_type_begin(gep), end = gep_type_end(gep); t != end; ++t) {
        const Shape s = of(t.getOperand());
        if (s.varying() || (s.kind == Shape::Strided && t.getOperand()->getType()->getIntegerBitWidth() != 64)) return Shape::var();
        if (s.kind == Shape::Strided) stride += s.stride * int64_t(dl.getTypeAllocSize(t.getIndexedType()));
      }
      return strided(stride, rows);
    }
    case Instruction::Trunc: case Instruction::Freeze: if (!op(0).varying()) return op(0); break;
    case Instruction::PtrToInt: case Instruction::IntToPtr:
      if (!op(0).varying() && f_.getParent()->getDataLayout().getTypeSizeInBits(i.getType()) == 64 &&
          f_.getParent()->getDataLayout().getTypeSizeInBits(i.getOperand(0)->getType()) == 64) return op(0);
      break;
    case Instruction::SExt: case Instruction::ZExt: return extend(i, op(0));
    case Instruction::Select:
      if (op(0).kind == Shape::Uniform && op(1).kind == Shape::Strided && op(1).kind == op(2).kind && op(1).stride == op(2).stride) return {Shape::Strided, rows, op(1).stride};
      break;
    default: break;
  }
  return Shape::var();
}

Shape ShapeAnalysis::call(const CallInst& c) const {
  const TileConfig& t = config_;
  const TileOpInfo op = tile_op(c);
  auto position = [&](int axis) -> Shape {
    switch (t.space) {
      case Space::Grid: case Space::Block:
        if (t.whole_block) return axis == t.axis ? strided(1, false) : Shape{Shape::Uniform, t.rows > 1, 0};
        return axis == t.axis ? strided(1, false) : Shape{Shape::Uniform, axis == t.row_axis && t.rows > 1, 0};
      case Space::Linear: case Space::List: return Shape::var();
    }
    return Shape::var();
  };
  if (t.threads() == 1 && c.getType() != Type::getVoidTy(c.getContext())) return {};
  switch (op.op) {
    case TileOp::Gid: return position(op.axis);
    case TileOp::Thread:
      if (t.space == Space::Linear || t.axis == 0) return strided(1, t.rows > 1);
      return Shape::var();
    case TileOp::Lane: return strided(1, t.rows > 1);
    case TileOp::Private: case TileOp::All: case TileOp::State: case TileOp::Total: case TileOp::Count: return {};
    case TileOp::Restore: {
      const ContextSlot& s = slots_->slots[op.index];
      return s.scope == ContextSlot::PerTile ? Shape{} : s.scope == ContextSlot::PerRow ? Shape{Shape::Uniform, true, 0} : Shape::var();
    }
    default: break;
  }
  const ir::IntrInfo what = intrinsic(c);
  switch (what.id) {
    case Intr::Tid: return position(what.axis);
    case Intr::Ctaid: return t.space == Space::Block || t.space == Space::Linear ? Shape{} : Shape::var();
    case Intr::Ntid: case Intr::Nctaid: case Intr::DynShared: case Intr::GridId: case Intr::SharedSize: return {};
    // Warp operations whose member mask is the same for all lanes give all lanes of the warp the same result. A row is one warp.
    case Intr::ActiveMask: return {Shape::Uniform, t.rows > 1, 0};
    case Intr::VoteAll: case Intr::VoteAny: case Intr::VoteUni: case Intr::VoteBallot: case Intr::Redux:
      return of(c.getArgOperand(1)).kind == Shape::Uniform && t.width() == int(ir::kWarp) ? Shape{Shape::Uniform, t.rows > 1, 0} : Shape::var();
    case Intr::None: break;
    default:
      if (what.convergent) return Shape::var();
  }
  const StringRef name = callee_name(c);
  if (name == "gw_rt_clock64" || name == "gw_rt_globaltimer") return {};
  if (name.starts_with("gw_rt_")) return Shape::var();
  bool rows = false;
  for (const Value* a : c.args()) {
    const Shape s = of(a);
    if (s.kind != Shape::Uniform) return Shape::var();
    rows |= s.rows;
  }
  return {Shape::Uniform, rows, 0};
}

void ShapeAnalysis::set_join(const BasicBlock* bb) {
  if (join_.insert(bb).second) changed_ = true;
}

void ShapeAnalysis::branch_diverges(const BasicBlock* bb) {
  divergent_branch_.insert(bb);
  changed_ = true;
  SmallVector<const BasicBlock*, 2> targets(successors(bb));
  spread(loops_.getLoopFor(bb), targets, bb);
}

void ShapeAnalysis::loop_diverges(const Loop* l) {
  if (!divergent_loop_.insert(l).second) return;
  changed_ = true;
  // Threads leave in different iterations: values that change inside the loop differ behind it.
  SmallVector<BasicBlock*, 4> exits;
  l->getUniqueExitBlocks(exits);
  for (const BasicBlock* e : exits) set_join(e);
  // Behind the loop its exits are the successors of one divergent branch.
  SmallVector<const BasicBlock*, 4> targets(exits.begin(), exits.end());
  spread(l->getParentLoop(), targets, l->getHeader());
}

// Threads that are together at `from` continue at different `targets`. Marks the blocks where different paths meet again, and the loops that some threads leave
// while others stay. Each block gets the label of the last place that all paths to it have gone through.
void ShapeAnalysis::spread(const Loop* level, ArrayRef<const BasicBlock*> targets, const BasicBlock* from) {
  DenseMap<const BasicBlock*, const BasicBlock*> label;
  SmallPtrSet<const BasicBlock*, 4> ends;                  // labels that reach the back edge or an exit of `level`
  unsigned pending_exits = 0;
  auto arrive = [&](const BasicBlock* to, const BasicBlock* with) {
    if (level && (to == level->getHeader() || !level->contains(to))) {
      ends.insert(with);
      pending_exits += !level->contains(to);
      return;
    }
    auto [it, fresh] = label.try_emplace(to, with);
    if (!fresh && it->second != with) it->second = to, set_join(to);
  };
  for (const BasicBlock* t : targets) arrive(t, t);
  for (unsigned n = order_.lookup(from) + 1; n < blocks_.size(); n++) {
    const BasicBlock* bb = blocks_[n];
    auto it = label.find(bb);
    if (it == label.end()) continue;
    const BasicBlock* with = it->second;
    for (const BasicBlock* s : successors(bb)) {
      if (order_.lookup(s) <= n && !(level && s == level->getHeader())) continue;  // back edge of an inner loop
      arrive(s, with);
    }
  }
  if (level && ends.size() > 1 && pending_exits) loop_diverges(level);
}

}  // namespace gw::vec
