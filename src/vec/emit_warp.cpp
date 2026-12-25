// emit_warp.cpp - operations between the lanes of a warp. See emitter.h.
//
// A row of the tile is one warp of 32 threads: the choice of tiles makes sure of it. Lanes behind the end of the block, and lanes that do not take part, are
// inactive: what is read from them is unspecified but defined.
#include <llvm/Analysis/VectorUtils.h>
#include <llvm/IR/IntrinsicsX86.h>
#include <llvm/IR/Module.h>

#include "vec/emitter.h"

using namespace llvm;

namespace gw::vec {

using ir::Intr;
using ir::Op;

Value* Emitter::warp_bits(const Mask& m, Value* v, int row) {
  const Mask who = v ? both(m, v, false) : m;
  Type* i32 = b_.getInt32Ty();
  if (who.all) return b_.getInt32(~0u);
  Value* all = b_.getInt32(0);
  for (int p = 0; p < parts_; p++) all = b_.CreateOr(all, b_.CreateShl(b_.CreateZExtOrTrunc(bits(who, row, p), i32), p * lanes_ % 32));
  return all;
}

Value* Emitter::warp_vector(Value* v, int row) {
  SmallVector<Value*, 8> pieces;
  for (int p = 0; p < parts_; p++) pieces.push_back(vec(v, row, p));
  return pieces.size() == 1 ? pieces[0] : concatenateVectors(b_, pieces);
}

// Hands the 32 elements of `v` to the lanes of a row.
void Emitter::set_from_warp(const CallInst& c, unsigned field, int row, Value* v) {
  Rep& rep = c.getType()->isStructTy() ? field_[{&c, field}] : rep_[&c];
  if (row == 0) rep.vec.clear();
  for (int p = 0; p < parts_; p++) {
    SmallVector<int, 32> pick;
    for (int l = 0; l < lanes_; l++) pick.push_back(p * lanes_ + l);
    rep.vec.push_back(parts_ == 1 ? v : b_.CreateShuffleVector(v, pick));
  }
}

Constant* neutral_element(ir::IntrInfo what, Type* t) {
  const unsigned bits = t->getScalarSizeInBits();
  if (t->isFloatingPointTy()) {
    if (what.op == Op::Add) return ConstantFP::getNegativeZero(t);
    return ConstantFP::getNaN(t);  // loses against every number
  }
  switch (what.op) {
    case Op::And: return Constant::getAllOnesValue(t);
    case Op::Min: return ConstantInt::get(t, what.is_signed ? APInt::getSignedMaxValue(bits) : APInt::getMaxValue(bits));
    case Op::Max: return ConstantInt::get(t, what.is_signed ? APInt::getSignedMinValue(bits) : APInt(bits, 0));
    case Op::Mul: return ConstantInt::get(t, 1);
    default: return Constant::getNullValue(t);
  }
}

Value* Emitter::reduce(ir::IntrInfo what, Value* v) {
  const bool fp = v->getType()->isFPOrFPVectorTy();
  if (fp && (what.op == Op::Min || what.op == Op::Max)) {
    for (unsigned n = 32; n > 1; n /= 2) {
      SmallVector<int, 16> low, high;
      for (unsigned l = 0; l < n / 2; l++) low.push_back(int(l)), high.push_back(int(n / 2 + l));
      v = fp_min_max(b_, b_.CreateShuffleVector(v, low), b_.CreateShuffleVector(v, high), what.op == Op::Max);
    }
    return b_.CreateExtractElement(v, uint64_t(0));
  }
  switch (what.op) {
    case Op::Add: return fp ? b_.CreateFAddReduce(neutral_element(what, v->getType()->getScalarType()), v) : b_.CreateAddReduce(v);  // in order of lanes
    case Op::Mul: if (!fp) return b_.CreateMulReduce(v); break;
    case Op::And: return b_.CreateAndReduce(v);
    case Op::Or: return b_.CreateOrReduce(v);
    case Op::Xor: return b_.CreateXorReduce(v);
    case Op::Min: return b_.CreateIntMinReduce(v, what.is_signed);
    case Op::Max: return b_.CreateIntMaxReduce(v, what.is_signed);
    default: break;
  }
  refuse("warp reduction");
}

void Emitter::warp(CallInst& c, ir::IntrInfo what, const Mask& m) {
  if (what.id == Intr::WarpSync) return;  // the lanes run in step
  if (t_.width() != int(ir::kWarp)) refuse("warp operation in a tile that is not made of warps");
  Type* i32 = b_.getInt32Ty();
  auto* v32 = FixedVectorType::get(i32, 32);
  auto splat = [&](Value* v) { return b_.CreateVectorSplat(32, v); };
  auto constant = [&](uint32_t v) { return splat(b_.getInt32(v)); };
  SmallVector<Constant*, 32> numbers, single;
  for (uint32_t l = 0; l < 32; l++) numbers.push_back(b_.getInt32(l)), single.push_back(b_.getInt32(1u << l));
  Value *lane = ConstantVector::get(numbers), *bit = ConstantVector::get(single);
  Value* member = what.id == Intr::ActiveMask ? nullptr : c.getArgOperand(c.arg_size() - 1);
  const bool one_mask = member && shapes_.of(member).kind == Shape::Uniform;
  const bool scalar_result = !shapes_.of(&c).varying() && !c.getType()->isStructTy();
  Values scalars;

  for (int r = 0; r < rows_; r++) {
    Value* active = warp_bits(m, nullptr, r);
    auto from_bits = [&](Value* b) { return b_.CreateICmpNE(b_.CreateAnd(splat(b), bit), constant(0)); };
    switch (what.id) {
      case Intr::ActiveMask: scalars.push_back(active); break;

      case Intr::VoteAll: case Intr::VoteAny: case Intr::VoteUni: case Intr::VoteBallot: {
        // yes, no: active lanes that say so. With one member mask for all, the result is a scalar.
        Value* yes = warp_bits(m, c.getArgOperand(0), r);
        Value* no = b_.CreateXor(active, yes);
        auto answer = [&](Value* y, Value* n, Value* zero) -> Value* {
          if (what.id == Intr::VoteBallot) return y;
          if (what.id == Intr::VoteAll) return b_.CreateICmpEQ(n, zero);
          if (what.id == Intr::VoteAny) return b_.CreateICmpNE(y, zero);
          return b_.CreateOr(b_.CreateICmpEQ(y, zero), b_.CreateICmpEQ(n, zero));
        };
        if (scalar_result) {
          Value* k = scalar(member, r);
          scalars.push_back(answer(b_.CreateAnd(yes, k), b_.CreateAnd(no, k), b_.getInt32(0)));
        } else {
          Value* k = warp_vector(member, r);
          set_from_warp(c, 0, r, answer(b_.CreateAnd(splat(yes), k), b_.CreateAnd(splat(no), k), constant(0)));
        }
        break;
      }

      case Intr::Redux: {
        Value* v = warp_vector(c.getArgOperand(0), r);
        Value* none = b_.CreateVectorSplat(32, neutral_element(what, c.getType()));
        if (one_mask) {
          Value* total = reduce(what, b_.CreateSelect(from_bits(b_.CreateAnd(active, scalar(member, r))), v, none));
          if (scalar_result) scalars.push_back(total);
          else set_from_warp(c, 0, r, b_.CreateVectorSplat(32, total));
          break;
        }
        // One group of lanes with equal masks after the other.
        Value* masks = warp_vector(member, r);
        AllocaInst *left = entry_alloca(b_, i32, "left"), *result = entry_alloca(b_, v->getType(), "redux");
        b_.CreateStore(active, left);
        b_.CreateStore(Constant::getNullValue(v->getType()), result);
        if_then(b_, b_.CreateICmpNE(active, b_.getInt32(0)), [&] {
          do_while(b_, "groups", [&] {
            Value* rest = b_.CreateLoad(i32, left);
            Value* first = b_.CreateBinaryIntrinsic(Intrinsic::cttz, rest, b_.getTrue());
            Value* k = b_.CreateExtractElement(masks, first);
            Value* total = reduce(what, b_.CreateSelect(from_bits(b_.CreateAnd(active, k)), v, none));
            Value* same = b_.CreateICmpEQ(masks, splat(k));
            b_.CreateStore(b_.CreateSelect(same, b_.CreateVectorSplat(32, total), b_.CreateLoad(v->getType(), result)), result);
            rest = b_.CreateAnd(rest, b_.CreateNot(b_.CreateBitCast(same, i32)));
            b_.CreateStore(rest, left);
            return b_.CreateICmpNE(rest, b_.getInt32(0));
          });
        });
        set_from_warp(c, 0, r, b_.CreateLoad(v->getType(), result));
        break;
      }

      case Intr::MatchAny: case Intr::MatchAll: {
        Value* keys = warp_vector(c.getArgOperand(0), r);
        Value* masks = one_mask ? splat(scalar(member, r)) : warp_vector(member, r);
        // Lanes with the key of each lane, over all active lanes.
        AllocaInst *left = entry_alloca(b_, i32, "left"), *result = entry_alloca(b_, v32, "equal");
        b_.CreateStore(active, left);
        b_.CreateStore(constant(0), result);
        if_then(b_, b_.CreateICmpNE(active, b_.getInt32(0)), [&] {
          do_while(b_, "keys", [&] {
            Value* rest = b_.CreateLoad(i32, left);
            Value* first = b_.CreateBinaryIntrinsic(Intrinsic::cttz, rest, b_.getTrue());
            Value* same = b_.CreateICmpEQ(keys, splat(b_.CreateExtractElement(keys, first)));
            Value* who = b_.CreateAnd(b_.CreateBitCast(same, i32), active);
            b_.CreateStore(b_.CreateSelect(same, splat(who), b_.CreateLoad(v32, result)), result);
            rest = b_.CreateAnd(rest, b_.CreateNot(who));
            b_.CreateStore(rest, left);
            return b_.CreateICmpNE(rest, b_.getInt32(0));
          });
        });
        Value *equal = b_.CreateAnd(b_.CreateLoad(v32, result), masks), *members = b_.CreateAnd(splat(active), masks);
        Value* all = b_.CreateICmpEQ(equal, members);
        set_from_warp(c, 0, r, what.id == Intr::MatchAny ? equal : b_.CreateSelect(all, members, constant(0)));
        set_from_warp(c, 1, r, what.id == Intr::MatchAny ? b_.CreateICmpNE(equal, constant(0)) : all);
        break;
      }

      case Intr::ShflUp: case Intr::ShflDown: case Intr::ShflBfly: case Intr::ShflIdx: {
        // As in the PTX manual: c holds the clamp value in bits 0-4 and the split mask in bits 8-12.
        Value *v = warp_vector(c.getArgOperand(0), r), *b = b_.CreateAnd(warp_vector(c.getArgOperand(1), r), constant(31));
        Value* control = warp_vector(c.getArgOperand(2), r);
        Value *clamp = b_.CreateAnd(control, constant(31)), *split = b_.CreateAnd(b_.CreateLShr(control, constant(8)), constant(31));
        Value* low = b_.CreateAnd(lane, split);
        Value* high = b_.CreateOr(low, b_.CreateAnd(clamp, b_.CreateNot(split)));
        Value *from, *valid;
        if (what.id == Intr::ShflUp) {
          from = b_.CreateSub(lane, b);
          valid = b_.CreateICmpSGE(from, high);
        } else {
          if (what.id == Intr::ShflDown) from = b_.CreateAdd(lane, b);
          else if (what.id == Intr::ShflBfly) from = b_.CreateXor(lane, b);
          else from = b_.CreateOr(low, b_.CreateAnd(b, b_.CreateNot(split)));
          valid = b_.CreateICmpSLE(from, high);
        }
        from = b_.CreateAnd(b_.CreateSelect(valid, from, lane), constant(31));
        Value* moved;
        if (auto* k = dyn_cast<Constant>(from)) {
          SmallVector<int, 32> pick;
          for (unsigned l = 0; l < 32; l++) pick.push_back(int(cast<ConstantInt>(k->getAggregateElement(l))->getZExtValue()));
          moved = b_.CreateShuffleVector(v, pick);
        } else if (options_.avx512) {
          auto half = [&](Value* x, int h) {
            SmallVector<int, 16> pick;
            for (int l = 0; l < 16; l++) pick.push_back(h * 16 + l);
            return b_.CreateShuffleVector(x, pick);
          };
          auto permute = [&](int h) {
            return static_cast<Value*>(b_.CreateIntrinsic(Intrinsic::x86_avx512_vpermi2var_d_512, {}, {half(v, 0), half(from, h), half(v, 1)}));
          };
          moved = concatenateVectors(b_, {permute(0), permute(1)});
        } else {
          AllocaInst* memory = entry_alloca(b_, v32, "exchange", 32);
          b_.CreateStore(v, memory);
          moved = b_.CreateMaskedGather(v32, b_.CreateGEP(i32, memory, from), Align(4));
        }
        set_from_warp(c, 0, r, moved);
        set_from_warp(c, 1, r, valid);
        break;
      }
      default: refuse("warp operation " + callee_name(c).str());
    }
  }
  if (scalar_result) rep_[&c].scalar = scalars;
}

}  // namespace gw::vec
