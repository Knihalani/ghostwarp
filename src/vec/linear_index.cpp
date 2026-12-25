#include "vec/linear_index.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/MDBuilder.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PatternMatch.h>

#include <vector>

#include "vec/prepare.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace gw::vec {
namespace {

constexpr uint64_t kLeastWidth = 16;  // rows that are known to be shorter than a register are not worth it

// `index` divided by something that does not depend on the thread.
struct Division {
  enum Result { Quotient, Remainder, Start /* quotient * divisor */ };
  Instruction* at = nullptr;
  Value* by = nullptr;
  Result result = Quotient;
  bool is_signed = false;
};

Division division_of(Instruction& i, const Value* index) {
  if (i.getNumOperands() != 2 || i.getOperand(0) != index) return {};
  Value* by = i.getOperand(1);
  const APInt* c;
  auto power_of_two = [&](unsigned shift) { return ConstantInt::get(i.getType(), 1ull << shift); };
  switch (i.getOpcode()) {
    case Instruction::SDiv: return {&i, by, Division::Quotient, true};
    case Instruction::SRem: return {&i, by, Division::Remainder, true};
    case Instruction::UDiv: return {&i, by, Division::Quotient, false};
    case Instruction::URem: return {&i, by, Division::Remainder, false};
    // The index is not negative, so both shifts divide.
    case Instruction::LShr: case Instruction::AShr:
      if (match(by, m_APInt(c)) && c->ult(31)) return {&i, power_of_two(unsigned(c->getZExtValue())), Division::Quotient, false};
      return {};
    case Instruction::And:
      if (match(by, m_APInt(c)) && c->isMask() && c->ult(1u << 30)) return {&i, ConstantInt::get(i.getType(), *c + 1), Division::Remainder, false};
      if (match(by, m_APInt(c)) && c->isNegatedPowerOf2() && c->countr_zero() < 31) return {&i, power_of_two(c->countr_zero()), Division::Start, false};
      return {};
    default: return {};
  }
}

// The same computation, instruction by instruction.
bool same_value(const Value* a, const Value* b) {
  if (a == b) return true;
  const auto *x = dyn_cast<Instruction>(a), *y = dyn_cast<Instruction>(b);
  if (!x || !y || !x->isSameOperationAs(y)) return false;
  for (unsigned k = 0; k < x->getNumOperands(); k++) if (!same_value(x->getOperand(k), y->getOperand(k))) return false;
  return true;
}

// Recomputes a launch invariant value at the top of the kernel.
Value* copy_to(Builder& b, Value* v) {
  auto* i = dyn_cast<Instruction>(v);
  if (!i) return v;
  Instruction* copy = i->clone();
  copy->dropPoisonGeneratingFlags();
  for (Use& u : copy->operands()) if (isa<Instruction>(u)) u.set(copy_to(b, u));
  return b.Insert(copy, i->getName());
}

class Splitter {
 public:
  explicit Splitter(Function& f) : f_(f), b_(f.getContext()) {}

  bool run() {
    if (calls_runtime(f_)) return false;  // which gets to know the number of the thread
    for (Instruction& i : instructions(f_)) {
      const TileOpInfo op = tile_op(i);
      if (op.op != TileOp::Gid) continue;
      if (op.axis == 0) index_ = &i;
      if (op.axis == 1) return false;
    }
    if (!index_ || !find_width()) return false;

    // Everything below is computed once per launch or per row.
    b_.SetInsertPoint(index_->getNextNode());
    Value *given = copy_to(b_, width_.by), *zero = b_.getInt32(0);
    Value* negative = width_.is_signed ? b_.CreateICmpSLT(given, zero) : static_cast<Value*>(b_.getFalse());
    Value* width = b_.CreateSelect(negative, b_.CreateNeg(given), given);
    // Zero is possible only if no thread divides by it.
    width = b_.CreateBinaryIntrinsic(Intrinsic::umax, width, b_.getInt32(1), nullptr, "width");
    Value *x = position(0, width_.by), *y = position(1, nullptr);
    Value* start = b_.CreateMul(y, width, "row.start");
    Value* index = b_.CreateAdd(start, x, "index");
    Value* quotient = b_.CreateSelect(negative, b_.CreateNeg(y), y);
    b_.CreateCall(declare_tile_op(*f_.getParent(), TileOp::Rows), {b_.CreateZExt(width, b_.getInt64Ty())});

    for (const Division& d : find_divisions()) {
      if (d.result == Division::Quotient) replace_products(d.at, start, x);
      replace(d.at, d.result == Division::Quotient ? quotient : d.result == Division::Remainder ? x : start);
    }
    rename_clips();
    index_->replaceAllUsesWith(index);
    index_->eraseFromParent();
    return true;
  }

 private:
  // The first division by something suitable decides. If there are others, they stay what they are: divisions of y * width + x.
  bool find_width() {
    for (Instruction& i : instructions(f_)) {
      const Division d = division_of(i, index_);
      const APInt* c;
      if (!d.at || !d.by->getType()->isIntegerTy(32) || !launch_invariant(d.by)) continue;
      if (match(d.by, m_APInt(c)) && (c->isNegative() || c->ult(kLeastWidth))) continue;
      width_ = d;
      return true;
    }
    return false;
  }

  bool same_width(const Value* v) const { return same_value(v, width_.by); }

  std::vector<Division> find_divisions() const {
    std::vector<Division> list;
    const bool sign_matters = !isa<ConstantInt>(width_.by);
    for (Instruction& i : instructions(f_)) {
      const Division d = division_of(i, index_);
      if (d.at && same_width(d.by) && (d.is_signed == width_.is_signed || !sign_matters)) list.push_back(d);
    }
    return list;
  }

  // Not above the index itself, which is less than its known limit. A constant limit says more.
  Value* position(int axis, Value* below) {
    CallInst* v = b_.CreateCall(declare_tile_op(*f_.getParent(), TileOp::Gid, axis), {}, axis ? "y" : "x");
    if (MDNode* range = index_->getMetadata(LLVMContext::MD_range)) v->setMetadata(LLVMContext::MD_range, range);
    if (auto* c = dyn_cast_or_null<ConstantInt>(below)) v->setMetadata(LLVMContext::MD_range, MDBuilder(f_.getContext()).createRange(APInt(32, 0), c->getValue()));
    return v;
  }

  // Compilers write  i % width  as  i - i / width * width.
  void replace_products(Instruction* quotient, Value* start, Value* x) {
    SmallVector<Instruction*, 4> products;
    for (User* u : quotient->users()) {
      auto* i = cast<Instruction>(u);
      Value* other;
      const APInt* c;
      const bool shifted = match(i, m_Shl(m_Specific(quotient), m_APInt(c))) && c->ult(31) && match(width_.by, m_SpecificInt(1ull << c->getZExtValue()));
      if (shifted || (match(i, m_c_Mul(m_Specific(quotient), m_Value(other))) && same_width(other))) products.push_back(i);
    }
    for (Instruction* p : products) {
      SmallVector<Instruction*, 4> differences;
      for (User* u : p->users()) if (match(u, m_Sub(m_Specific(index_), m_Specific(p)))) differences.push_back(cast<Instruction>(u));
      for (Instruction* d : differences) replace(d, x);
      replace(p, start);
    }
  }

  void rename_clips() {
    for (Instruction& i : instructions(f_)) {
      if (tile_op(i).op != TileOp::Clip) continue;
      auto& c = cast<CallInst>(i);
      if (cast<ConstantInt>(c.getArgOperand(0))->isZero()) c.setArgOperand(0, b_.getInt32(kLinearAxis));
    }
  }

  static void replace(Instruction* i, Value* v) {
    i->replaceAllUsesWith(v);
    i->eraseFromParent();
  }

  Function& f_;
  Builder b_;
  Instruction* index_ = nullptr;
  Division width_;
};

}  // namespace

bool split_linear_index(Function& f) { return Splitter(f).run(); }

}  // namespace gw::vec
