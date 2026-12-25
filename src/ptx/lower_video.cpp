// Video instructions: a few narrow lanes, computed exactly in wide integers. See video.h.
#include "ptx/lower.h"

namespace gw::ptx {

using llvm::Value;
using llvm::Intrinsic::ID;

// r limited to what fits into `bits`. r is wider than that and signed.
static Value* clamp(llvm::IRBuilder<>& b, Value* r, unsigned bits, bool is_signed) {
  const unsigned width = r->getType()->getIntegerBitWidth();
  const llvm::APInt low = is_signed ? llvm::APInt::getSignedMinValue(bits).sext(width) : llvm::APInt::getZero(width);
  const llvm::APInt high = is_signed ? llvm::APInt::getSignedMaxValue(bits).sext(width) : llvm::APInt::getMaxValue(bits).zext(width);
  r = b.CreateBinaryIntrinsic(llvm::Intrinsic::smax, r, llvm::ConstantInt::get(r->getType(), low));
  return b.CreateBinaryIntrinsic(llvm::Intrinsic::smin, r, llvm::ConstantInt::get(r->getType(), high));
}

void FunctionLowering::video(const Inst& inst) {
  const Video& v = *inst.video;
  Value* const both = b_.CreateOr(b_.CreateShl(resize(source(2), 64, false), 32), resize(source(1), 64, false));
  Value* const c = inst.ops.size() > 3 ? source(3) : b_.getInt32(0);
  const auto field = [&](Video::Field f, unsigned bits, bool sign) {
    return resize(b_.CreateTrunc(b_.CreateLShr(both, f.shift), int_type(f.width)), bits, sign);
  };
  if (v.kind == Video::Kind::MultiplyAdd) {
    return result(video_multiply_add(v, field(v.lane[0].a, 128, v.signed_a), field(v.lane[0].b, 128, v.signed_b), c));
  }

  Value* r = c;
  for (unsigned i = 0; i < v.lanes; i++) {
    const Video::Lane& lane = v.lane[i];
    Value* x = video_lane(v, field(lane.a, 64, v.signed_a), field(lane.b, 64, v.signed_b));
    if (v.saturate) x = clamp(b_, x, lane.d.width, v.signed_d);
    Value* const low = b_.CreateTrunc(x, b_.getInt32Ty());
    switch (v.then) {
      case Video::Then::Merge: {
        const uint32_t mask = (lane.d.width == 32 ? ~0u : (1u << lane.d.width) - 1) << lane.d.shift;
        r = b_.CreateOr(b_.CreateAnd(b_.CreateShl(low, lane.d.shift), mask), b_.CreateAnd(r, ~mask));
        break;
      }
      case Video::Then::Add: r = b_.CreateAdd(r, low); break;
      default: {                     // with the 33 bits that the manual keeps of a result that is not clamped
        const ID function = v.then == Video::Then::Min ? llvm::Intrinsic::smin : llvm::Intrinsic::smax;
        x = resize(b_.CreateTrunc(x, int_type(33)), 64, true);
        r = b_.CreateTrunc(b_.CreateBinaryIntrinsic(function, x, resize(r, 64, v.signed_d)), b_.getInt32Ty());
      }
    }
  }
  result(r);
}

// One lane of everything but vmad, on 64-bit numbers that hold 33 significant bits at most.
Value* FunctionLowering::video_lane(const Video& v, Value* a, Value* b) {
  switch (v.kind) {
    case Video::Kind::Add: return b_.CreateAdd(a, b);
    case Video::Kind::Sub: return b_.CreateSub(a, b);
    case Video::Kind::Average: {     // halves are rounded away from zero
      Value* const sum = b_.CreateAdd(a, b);
      return b_.CreateAShr(b_.CreateAdd(sum, b_.CreateZExt(b_.CreateICmpSGE(sum, b_.getInt64(0)), b_.getInt64Ty())), 1);
    }
    case Video::Kind::Distance: return b_.CreateBinaryIntrinsic(llvm::Intrinsic::abs, b_.CreateSub(a, b), b_.getFalse());
    case Video::Kind::Min: return b_.CreateBinaryIntrinsic(llvm::Intrinsic::smin, a, b);
    case Video::Kind::Max: return b_.CreateBinaryIntrinsic(llvm::Intrinsic::smax, a, b);
    case Video::Kind::Compare: return b_.CreateZExt(comparison(v.compare, Type::S64, a, b), b_.getInt64Ty());
    default: {
      Value* const amount = v.wrap ? b_.CreateAnd(b, 31) : b_.CreateBinaryIntrinsic(llvm::Intrinsic::umin, b, b_.getInt64(32));
      return v.kind == Video::Kind::ShiftLeft ? b_.CreateShl(a, amount) : b_.CreateAShr(a, amount);
    }
  }
}

// (a * b + c) >> scale. The result is unsigned if nothing in it is signed or negated.
Value* FunctionLowering::video_multiply_add(const Video& v, Value* a, Value* b, Value* c) {
  const bool is_signed = v.signed_a || v.signed_b || v.negate_product || v.negate_c;
  Value* product = b_.CreateMul(a, b);
  if (v.negate_product) product = b_.CreateNeg(product);
  Value* const addend = resize(v.negate_c ? b_.CreateNot(c) : c, 128, is_signed);
  Value* sum = b_.CreateAdd(product, addend);
  if (v.negate_c || v.plus_one) sum = b_.CreateAdd(sum, constant(sum->getType(), 1));
  sum = b_.CreateAShr(sum, v.scale);
  if (v.saturate) sum = clamp(b_, sum, 32, is_signed);
  return b_.CreateTrunc(sum, b_.getInt32Ty());
}

}  // namespace gw::ptx
