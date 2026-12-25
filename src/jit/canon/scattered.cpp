#include "jit/canon/scattered.h"

#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>

namespace gw::jit {
using namespace llvm;

namespace {

// v without undefined lanes, as far as they are visible. Instructions are changed in place: a value in place of an undefined one is fine for every user.
Value* with_defined_lanes(Value* v, unsigned depth = 0) {
  if (isa<UndefValue>(v)) return Constant::getNullValue(v->getType());
  if (auto* c = dyn_cast<ConstantVector>(v)) return Constant::replaceUndefsWith(c, Constant::getNullValue(c->getType()->getScalarType()));
  auto* i = dyn_cast<Instruction>(v);  // other constants have no undefined lanes, or hide them in an expression
  if (!i || depth == 8) return v;
  if (auto* s = dyn_cast<ShuffleVectorInst>(i)) {
    // Its operands stay as they are: LLVM recognises broadcasts by their undefined second operand, and crashes on some that have another one.
    SmallVector<int, 16> mask(s->getShuffleMask());
    for (int& lane : mask) lane = std::max(lane, 0);
    s->setShuffleMask(mask);
  }
  if (isa<GetElementPtrInst, CastInst, BinaryOperator>(i) && !i->isIntDivRem())  // no new divisors of zero
    for (Use& u : i->operands()) if (u->getType()->isVectorTy() || isa<UndefValue>(u)) u.set(with_defined_lanes(u, depth + 1));
  return v;
}

}  // namespace

void define_scattered_addresses(Module& m) {
  for (Function& f : m) for (Instruction& i : instructions(f)) {
    auto* call = dyn_cast<IntrinsicInst>(&i);
    if (!call) continue;
    const Intrinsic::ID id = call->getIntrinsicID();
    if (id != Intrinsic::masked_gather && id != Intrinsic::masked_scatter) continue;
    const unsigned address = id == Intrinsic::masked_gather ? 0 : 1;
    call->setArgOperand(address, with_defined_lanes(call->getArgOperand(address)));
  }
}

}  // namespace gw::jit
