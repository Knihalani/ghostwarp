// held_fp.cpp - see HeldFp in canon.h.
#include <llvm/Analysis/ConstantFolding.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Support/raw_ostream.h>

#include "jit/canon/canon.h"

namespace gw::jit::canon {
using namespace llvm;
using namespace llvm::PatternMatch;

namespace {

constexpr StringLiteral kPrefix = "gw.held.";

// Intrinsics whose value LLVM may rewrite into other arithmetic.
bool is_arithmetic(Intrinsic::ID id) {
  switch (id) {
    case Intrinsic::fma: case Intrinsic::fmuladd: case Intrinsic::sqrt: case Intrinsic::minnum: case Intrinsic::maxnum: case Intrinsic::minimum: case Intrinsic::maximum:
    case Intrinsic::floor: case Intrinsic::ceil: case Intrinsic::trunc: case Intrinsic::rint: case Intrinsic::nearbyint: case Intrinsic::roundeven:
      return true;
    default: return false;
  }
}

// What a multiplication by one does when the mode flushes denormals: zero with the sign of x for denormal x, else x. As integer operations, which
// nobody optimises away.
Value* flushed(IRBuilder<>& b, Value* x, bool plus_zero) {
  Type* i32 = b.getInt32Ty();
  if (auto* v = dyn_cast<VectorType>(x->getType())) i32 = VectorType::get(i32, v);
  Value* bits = b.CreateBitCast(x, i32);
  Value* tiny = b.CreateICmpEQ(b.CreateAnd(bits, ConstantInt::get(i32, 0x7F800000)), ConstantInt::get(i32, 0));
  Value* zero = plus_zero ? ConstantInt::get(i32, 0) : b.CreateAnd(bits, ConstantInt::get(i32, 0x80000000u));
  return b.CreateBitCast(b.CreateSelect(tiny, zero, bits), x->getType());
}

// x op constant == x except for denormals: LLVM would drop the operation. Null if this is not such an instruction.
Value* identity(IRBuilder<>& b, unsigned opcode, Value* l, Value* r) {
  if (!l->getType()->getScalarType()->isFloatTy()) return nullptr;
  auto one = [](Value* v, bool* negative) {
    const APFloat* c;
    if (!match(v, m_APFloat(c)) || !(c->isExactlyValue(1.0) || c->isExactlyValue(-1.0))) return false;
    *negative = c->isNegative();
    return true;
  };
  bool negative = false;
  auto signed_flush = [&](Value* x) { Value* v = flushed(b, x, false); return negative ? b.CreateFNeg(v) : v; };
  switch (opcode) {
    case Instruction::FMul:
      if (one(r, &negative)) return signed_flush(l);
      if (one(l, &negative)) return signed_flush(r);
      return nullptr;
    case Instruction::FDiv: return one(r, &negative) ? signed_flush(l) : nullptr;
    case Instruction::FAdd:
      if (match(l, m_AnyZeroFP())) std::swap(l, r);
      return match(r, m_AnyZeroFP()) ? flushed(b, l, /*plus_zero=*/match(r, m_PosZeroFP())) : nullptr;
    case Instruction::FSub:
      if (match(r, m_AnyZeroFP())) return flushed(b, l, /*plus_zero=*/match(r, m_NegZeroFP()));
      return match(l, m_NegZeroFP()) ? b.CreateFNeg(flushed(b, r, false)) : nullptr;
    default: return nullptr;
  }
}

}  // namespace

Function* HeldFp::holder(Module& m, const Op& op, FunctionType* type) {
  std::string name = (kPrefix + Twine(op.opcode) + "." + Twine(unsigned(op.pred)) + "." + Twine(op.intrinsic) + (op.contract ? ".c." : ".")).str();
  raw_string_ostream os(name);
  type->getParamType(0)->print(os);
  auto* f = cast<Function>(m.getOrInsertFunction(name, type).getCallee());
  if (ops_.try_emplace(f, op).second) {
    f->setMemoryEffects(MemoryEffects::none());
    f->setDoesNotThrow();
    f->setWillReturn();
    f->setSpeculatable();
  }
  return f;
}

void HeldFp::hold(Module& m) {
  for (Function& f : make_early_inc_range(m)) if (!f.isDeclaration()) hold(f);
}
void HeldFp::hold(Function& f) {
  for (Instruction& i : make_early_inc_range(instructions(f))) {
    Op op;
    SmallVector<Value*, 3> args;
    if (auto* b = dyn_cast<BinaryOperator>(&i); b && b->getType()->isFPOrFPVectorTy()) {
      op.opcode = b->getOpcode();
      op.contract = b->hasAllowContract();
      args = {b->getOperand(0), b->getOperand(1)};
    } else if (auto* c = dyn_cast<FCmpInst>(&i)) {
      op.opcode = Instruction::FCmp;
      op.pred = c->getPredicate();
      args = {c->getOperand(0), c->getOperand(1)};
    } else if (auto* n = dyn_cast<IntrinsicInst>(&i); n && is_arithmetic(n->getIntrinsicID())) {
      op.intrinsic = n->getIntrinsicID();
      args.assign(n->arg_begin(), n->arg_end());
    } else {
      continue;
    }
    SmallVector<Type*, 3> types;
    for (Value* a : args) types.push_back(a->getType());
    auto* call = CallInst::Create(holder(*f.getParent(), op, FunctionType::get(i.getType(), types, false)), args, "", &i);
    call->takeName(&i);
    i.replaceAllUsesWith(call);
    i.eraseFromParent();
  }
}

bool HeldFp::release(Module& m) {
  bool folded = false;
  for (Function& f : m) if (!f.isDeclaration()) folded |= release(f);
  for (auto& [holder, op] : ops_) holder->eraseFromParent();
  ops_.clear();
  return folded;
}
bool HeldFp::release(Function& f) {
  const DataLayout& dl = f.getParent()->getDataLayout();
  bool folded = false;
  // Only .ftz fp32 is affected by the mode. Constant folding reads it from the function.
  if (ftz_ == FtzMode::Mxcsr) f.addFnAttr("denormal-fp-math-f32", "preserve-sign,preserve-sign");
  for (Instruction& i : make_early_inc_range(instructions(f))) {
    auto* call = dyn_cast<CallInst>(&i);
    if (!call) {
      // xor (fcmp ...), true: release what InstCombine could not see. The comparison precedes its use in a block, but maybe not in this walk.
      Value* x;
      auto* compare = match(&i, m_Not(m_Value(x))) ? dyn_cast<FCmpInst>(x) : nullptr;
      if (compare && compare->hasOneUse()) {
        compare->setPredicate(compare->getInversePredicate());
        i.replaceAllUsesWith(compare);
        i.eraseFromParent();
      }
      continue;
    }
    auto it = ops_.find(call->getCalledFunction());
    if (it == ops_.end()) continue;
    const Op op = it->second;
    IRBuilder<> b(call);
    Value* v = nullptr;
    if (op.intrinsic) {
      SmallVector<Value*, 3> args(call->args());
      v = b.CreateIntrinsic(Intrinsic::ID(op.intrinsic), {call->getType()}, args);
    } else if (op.opcode == Instruction::FCmp) {
      v = b.CreateFCmp(op.pred, call->getArgOperand(0), call->getArgOperand(1));
    } else {
      Value *l = call->getArgOperand(0), *r = call->getArgOperand(1);
      if (ftz_ == FtzMode::Mxcsr && !(isa<Constant>(l) && isa<Constant>(r))) v = identity(b, op.opcode, l, r);
      if (!v) {
        v = b.Insert(BinaryOperator::Create(Instruction::BinaryOps(op.opcode), l, r));
        cast<Instruction>(v)->setHasAllowContract(op.contract);
      }
    }
    if (auto* n = dyn_cast<Instruction>(v)) {
      if (Constant* c = ConstantFoldInstruction(n, dl)) {
        n->eraseFromParent();
        v = c;
        folded = true;
      } else {
        n->takeName(call);
      }
    } else {
      folded = true;  // the builder folded it
    }
    call->replaceAllUsesWith(v);
    call->eraseFromParent();
  }
  return folded;
}

void resolve_contraction(Function& f) {
  auto contractible = [](Value* v, unsigned a, unsigned b) {
    auto* i = dyn_cast<Instruction>(v);
    return i && isa<FPMathOperator>(i) && (i->getOpcode() == a || i->getOpcode() == b) && i->hasAllowContract();
  };
  // A product is merged only if all its uses can take it: otherwise it is computed anyway, and whether to fuse would depend on taste.
  auto mergeable = [&](Value* v) {
    if (!contractible(v, Instruction::FMul, Instruction::FMul)) return false;
    return all_of(v->users(), [&](User* u) {
      if (!contractible(u, Instruction::FAdd, Instruction::FSub)) return false;
      return !(u->getOperand(0) == v && u->getOperand(1) == v);
    });
  };
  SmallVector<Instruction*, 32> sums;
  for (Instruction& i : instructions(f)) if (contractible(&i, Instruction::FAdd, Instruction::FSub)) sums.push_back(&i);
  // Decide for all before changing anything, so that the outcome does not depend on the order.
  SmallVector<int, 32> side;
  for (Instruction* s : sums) side.push_back(mergeable(s->getOperand(0)) ? 0 : mergeable(s->getOperand(1)) ? 1 : -1);
  for (size_t n = 0; n < sums.size(); n++) {
    if (side[n] < 0) continue;
    Instruction* s = sums[n];
    IRBuilder<> b(s);
    const bool minus = s->getOpcode() == Instruction::FSub;
    auto* product = cast<Instruction>(s->getOperand(side[n]));
    Value *x = product->getOperand(0), *y = product->getOperand(1), *z = s->getOperand(1 - side[n]);
    if (minus) side[n] == 0 ? z = b.CreateFNeg(z) : x = b.CreateFNeg(x);  // xy - z or z - xy
    Value* fused = b.CreateIntrinsic(Intrinsic::fma, {s->getType()}, {x, y, z});
    s->replaceAllUsesWith(fused);
    s->eraseFromParent();
  }
  for (Instruction& i : instructions(f)) if (isa<FPMathOperator>(i)) i.copyFastMathFlags(FastMathFlags());  // `set` would only add flags
}

}  // namespace gw::jit::canon
