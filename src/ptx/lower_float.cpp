// Floating point and conversions.
//
// Rounding happens once per instruction, as IEEE wants it. Where the machine has no instruction of the right width, the operation is done in a
// wider format whose result is exact or "rounded to odd": the last bit is set if anything was lost, which keeps the final rounding correct.
#include "ptx/lower.h"

#include "ptx/flush.h"

namespace gw::ptx {

using Kind = Operand::Kind;
namespace Intrinsic = llvm::Intrinsic;

namespace {

const char* mode_name(Rounding r) { return r == Rounding::Zero ? "rz" : r == Rounding::Down ? "rm" : "rp"; }
bool is_directed(Rounding r) { return r == Rounding::Zero || r == Rounding::Down || r == Rounding::Up; }

}  // namespace

// ---- helpers ----

FunctionLowering::Value* FunctionLowering::flush(Value* v) {
  if (llvm::isa<llvm::ConstantFP>(v)) {
    const llvm::APFloat& c = llvm::cast<llvm::ConstantFP>(v)->getValueAPF();
    return c.isDenormal() ? llvm::ConstantFP::getZero(v->getType(), c.isNegative()) : v;
  }
  return b_.CreateCall(m_.callee(kFlush, v->getType(), {v->getType()}, Effect::Pure), {v});
}

FunctionLowering::Value* FunctionLowering::extract(Value* packed, Type type, unsigned i) {
  const Type e = element(type);
  Value* const bits = b_.CreateTrunc(b_.CreateLShr(packed, i * ptx::bits(e)), int_type(ptx::bits(e)));
  return convert_bits(bits, ir(e));
}

FunctionLowering::Value* FunctionLowering::pack(llvm::ArrayRef<Value*> elements, Type type) {
  const unsigned bits = ptx::bits(element(type));
  Value* r = constant(ir(type), 0);
  for (unsigned i = 0; i < elements.size(); i++) {
    Value* const e = resize(convert_bits(elements[i], int_type(bits)), ptx::bits(type), false);
    r = b_.CreateOr(r, b_.CreateShl(e, i * bits));
  }
  return r;
}

// f16 or the bits of a bf16 to f32: always exact.
FunctionLowering::Value* FunctionLowering::extend(Value* v, Type from) {
  if (from == Type::BF16) return b_.CreateBitCast(b_.CreateShl(resize(v, 32, false), 16), b_.getFloatTy());
  return b_.CreateFPExt(v, b_.getFloatTy());
}

// f32 to bf16 is dropping 16 bits, after rounding. Infinity and the overflow to it come out right by themselves.
FunctionLowering::Value* FunctionLowering::to_bfloat(Value* v, Rounding mode) {
  Value* const bits = b_.CreateBitCast(v, b_.getInt32Ty());
  Value* const zero = b_.getInt32(0);
  Value* increment;                  // what to add before dropping the bits
  if (is_directed(mode)) {
    Value* const negative = b_.CreateICmpSLT(bits, zero);
    Value* const away = mode == Rounding::Zero ? b_.getFalse() : mode == Rounding::Up ? b_.CreateNot(negative) : negative;
    increment = b_.CreateSelect(away, b_.getInt32(0xffff), zero);
  } else {
    Value* const odd = b_.CreateAnd(b_.CreateLShr(bits, 16), 1);
    increment = b_.CreateAdd(b_.getInt32(0x7fff), odd);  // half an ulp, a tie only if the kept part is odd
  }
  Value* const rounded = b_.CreateTrunc(b_.CreateLShr(b_.CreateAdd(bits, increment), 16), b_.getInt16Ty());
  return b_.CreateSelect(b_.CreateFCmpUNO(v, v), b_.getInt16(0x7fff), rounded);
}

// f64 to f32, rounded to odd: an inexact result has its last bit set, so rounding it again to 22 bits or fewer is like rounding once.
FunctionLowering::Value* FunctionLowering::narrow_to_odd(Value* v) {
  llvm::Type* const f32 = b_.getFloatTy();
  llvm::Type* const i32 = b_.getInt32Ty();
  Value* const near = b_.CreateFPTrunc(v, f32);
  Value* const back = b_.CreateFPExt(near, v->getType());
  Value* const bits = b_.CreateBitCast(near, i32);
  Value* const inexact = b_.CreateFCmpONE(back, v);
  Value* const even = b_.CreateICmpEQ(b_.CreateAnd(bits, 1), b_.getInt32(0));
  // The neighbour on the other side of v has an odd last bit. Magnitudes order like integers.
  Value* const too_big = b_.CreateFCmpOGT(b_.CreateUnaryIntrinsic(Intrinsic::fabs, back), b_.CreateUnaryIntrinsic(Intrinsic::fabs, v));
  Value* const step = b_.CreateSelect(too_big, b_.getInt32(~0u), b_.getInt32(1));
  Value* const adjusted = b_.CreateSelect(b_.CreateAnd(inexact, even), b_.CreateAdd(bits, step), bits);
  return b_.CreateBitCast(adjusted, f32);
}

// a + b, rounded to odd. The error term is exact (Knuth's two-sum) as long as nothing overflows.
FunctionLowering::Value* FunctionLowering::sum_to_odd(Value* a, Value* b) {
  llvm::Type* const t = a->getType();
  llvm::Type* const bits_type = int_type(t->getPrimitiveSizeInBits());
  Value* const sum = b_.CreateFAdd(a, b);
  Value* const virtual_b = b_.CreateFSub(sum, a);
  Value* const error = b_.CreateFAdd(b_.CreateFSub(a, b_.CreateFSub(sum, virtual_b)), b_.CreateFSub(b, virtual_b));
  Value* const bits = b_.CreateBitCast(sum, bits_type);
  Value* const zero = llvm::ConstantFP::get(t, 0.0);
  Value* const inexact = b_.CreateFCmpONE(error, zero);  // false for NaN, which an infinite operand causes
  Value* const even = b_.CreateICmpEQ(b_.CreateAnd(bits, 1), constant(bits_type, 0));
  Value* const grows = b_.CreateICmpEQ(b_.CreateFCmpOGT(error, zero), b_.CreateFCmpOGT(sum, zero));  // the exact sum is larger in magnitude
  Value* const step = b_.CreateSelect(grows, constant(bits_type, 1), constant(bits_type, -1));
  Value* const adjusted = b_.CreateSelect(b_.CreateAnd(inexact, even), b_.CreateAdd(bits, step), bits);
  return b_.CreateBitCast(adjusted, t);
}

// The product of two f16 is exact in f32, and f32 has more than twice the bits of f16: one sum rounded to odd is enough. (A plain fma in f32 followed by a
// conversion, which is what a CPU without AVX512-FP16 would do for llvm.fma.f16, rounds twice.)
FunctionLowering::Value* FunctionLowering::half_fma(Value* a, Value* b, Value* c) {
  Value* const product = b_.CreateFMul(extend(a, Type::F16), extend(b, Type::F16));
  return b_.CreateFPTrunc(sum_to_odd(product, extend(c, Type::F16)), b_.getHalfTy());
}

// The same for bf16, in f64 because its exponents are those of f32.
FunctionLowering::Value* FunctionLowering::bfloat_fma(Value* a, Value* b, Value* c) {
  const auto wide = [&](Value* v) { return b_.CreateFPExt(extend(v, Type::BF16), b_.getDoubleTy()); };
  return to_bfloat(narrow_to_odd(sum_to_odd(b_.CreateFMul(wide(a), wide(b)), wide(c))), Rounding::Nearest);
}

FunctionLowering::Value* FunctionLowering::clamp_unit(Value* v) {
  Value* const zero = llvm::ConstantFP::get(v->getType(), 0.0);
  Value* const one = llvm::ConstantFP::get(v->getType(), 1.0);
  Value* const upper = b_.CreateSelect(b_.CreateFCmpOLT(v, one), v, one);
  return b_.CreateSelect(b_.CreateFCmpOGT(v, zero), upper, zero);  // NaN and -0 give +0
}

FunctionLowering::Value* FunctionLowering::approximate(const char* function, Type type, Value* v) {
  const std::string name = std::string("gw.approx.") + function + "." + std::string(ptx::name(type));
  return b_.CreateCall(m_.callee(name, v->getType(), {v->getType()}, Effect::Pure), {v});
}

// An operation in a directed rounding mode.
FunctionLowering::Value* FunctionLowering::rounded(const char* op, Rounding mode, Type type, llvm::ArrayRef<Value*> v) {
  const std::string name = std::string("gw.rnd.") + op + "." + mode_name(mode) + "." + std::string(ptx::name(type));
  const std::vector<llvm::Type*> types(v.size(), v[0]->getType());
  return b_.CreateCall(m_.callee(name, v[0]->getType(), types, Effect::Pure), v);
}

// ---- arithmetic ----

void FunctionLowering::arithmetic(const Inst& inst) {
  if (inst.rounding() == Rounding::NearestAway) fail_unsupported(inst, "rounding mode .rna");
  // Without a rounding modifier an add or mul may be fused with its neighbour, if the caller asked for that.
  llvm::FastMathFlags flags;
  const bool may_fuse = inst.op == Op::Add || inst.op == Op::Sub || inst.op == Op::Mul;
  flags.setAllowContract(m_.options.contract && may_fuse && inst.rounding() == Rounding::None);
  llvm::IRBuilderBase::FastMathFlagGuard restore(b_);
  b_.setFastMathFlags(flags);

  const Type t = inst.type;
  std::vector<Value*> v;
  for (size_t i = 1; i < inst.ops.size(); i++) {
    Value* x = source(i);
    const Type from = source_type(inst, i);
    if (from != t) {                 // mixed precision: f16 or bf16 operands of an f32 operation
      if (t != Type::F32) fail_unsupported(inst);
      x = extend(x, from);
    }
    v.push_back(flushes(inst, from) ? flush(x) : x);
  }
  if (!is_packed(t)) return result(float_operation(inst, t, v));

  const Type e = element(t);
  std::vector<Value*> r;
  for (unsigned i = 0; i < lanes(t); i++) {
    std::vector<Value*> elements;
    for (Value* x : v) {
      Value* const part = extract(x, t, i);
      elements.push_back(flushes(inst, e) ? flush(part) : part);
    }
    r.push_back(float_operation(inst, e, elements));
  }
  result(pack(r, t));
}

// One element, operands already flushed. Results are flushed and saturated here.
FunctionLowering::Value* FunctionLowering::float_operation(const Inst& inst, Type t, llvm::ArrayRef<Value*> v) {
  const Rounding mode = inst.rounding();
  const bool directed = is_directed(mode);
  const bool is_bf16 = t == Type::BF16;
  if (directed && t != Type::F32 && t != Type::F64) fail_unsupported(inst);

  // Operations on the bits.
  if (is_bf16 && inst.op == Op::Abs) return b_.CreateAnd(v[0], 0x7fff);
  if (is_bf16 && inst.op == Op::Neg) return b_.CreateXor(v[0], 0x8000);
  // Everything else on bf16, and tanh and ex2 on f16, is done in f32, which has enough spare bits to make the second rounding harmless.
  const bool approximates_half = t == Type::F16 && (inst.op == Op::Tanh || inst.op == Op::Ex2);
  if ((is_bf16 && inst.op != Op::Fma) || approximates_half) {
    std::vector<Value*> wide;
    for (Value* x : v) wide.push_back(extend(x, t));
    Value* const r = float_operation(inst, Type::F32, wide);
    return is_bf16 ? to_bfloat(r, Rounding::Nearest) : b_.CreateFPTrunc(r, b_.getHalfTy());
  }

  Value* r = nullptr;
  switch (inst.op) {
    case Op::Add: r = directed ? rounded("add", mode, t, v) : b_.CreateFAdd(v[0], v[1]); break;
    case Op::Sub: r = directed ? rounded("sub", mode, t, v) : b_.CreateFSub(v[0], v[1]); break;
    case Op::Mul: r = directed ? rounded("mul", mode, t, v) : b_.CreateFMul(v[0], v[1]); break;
    case Op::Mad: case Op::Fma:      // mad.f32 and mad.f64 are fused on every target since sm_20
      if (directed) r = rounded("fma", mode, t, v);
      else if (t == Type::F16) r = half_fma(v[0], v[1], v[2]);
      else if (is_bf16) r = bfloat_fma(v[0], v[1], v[2]);
      else r = b_.CreateIntrinsic(Intrinsic::fma, {v[0]->getType()}, v);
      break;
    case Op::Div:                    // .approx and .full may be less accurate than IEEE; there is nothing to gain from that
      r = directed ? rounded("div", mode, t, v) : b_.CreateFDiv(v[0], v[1]);
      break;
    case Op::Rcp:
      if (inst.has(Mod::Approx)) {
        r = t == Type::F64 ? high_word_reciprocal(v[0], false) : approximate("rcp", t, v[0]);
      } else {
        Value* const one = llvm::ConstantFP::get(v[0]->getType(), 1.0);
        r = directed ? rounded("div", mode, t, {one, v[0]}) : b_.CreateFDiv(one, v[0]);
      }
      break;
    case Op::Sqrt:
      if (inst.has(Mod::Approx)) r = approximate("sqrt", t, v[0]);
      else r = directed ? rounded("sqrt", mode, t, v) : b_.CreateUnaryIntrinsic(Intrinsic::sqrt, v[0]);
      break;
    case Op::Rsqrt:
      r = t == Type::F64 && inst.has(Mod::Ftz) ? high_word_reciprocal(v[0], true) : approximate("rsqrt", t, v[0]);
      break;
    case Op::Sin: r = approximate("sin", t, v[0]); break;
    case Op::Cos: r = approximate("cos", t, v[0]); break;
    case Op::Lg2: r = approximate("lg2", t, v[0]); break;
    case Op::Ex2: r = approximate("ex2", t, v[0]); break;
    case Op::Tanh: r = approximate("tanh", t, v[0]); break;
    case Op::Min: case Op::Max: r = min_max(inst, t, v); break;
    case Op::Abs: r = b_.CreateUnaryIntrinsic(Intrinsic::fabs, v[0]); break;
    case Op::Neg: r = b_.CreateFNeg(v[0]); break;
    case Op::Copysign: return b_.CreateBinaryIntrinsic(Intrinsic::copysign, v[1], v[0]);  // the magnitude of b with the sign of a
    default: fail_unsupported(inst);
  }
  if (flushes(inst, t)) r = flush(r);
  if (inst.has(Mod::Sat)) {
    if (is_bf16) return to_bfloat(clamp_unit(extend(r, t)), Rounding::Nearest);
    r = clamp_unit(r);
  }
  if (inst.has(Mod::Relu)) {
    if (is_bf16) fail_unsupported(inst);
    Value* const zero = llvm::ConstantFP::get(r->getType(), 0.0);
    r = b_.CreateSelect(b_.CreateFCmpOLT(r, zero), zero, r);
  }
  return r;
}

// rcp.approx.ftz.f64 and rsqrt.approx.ftz.f64 look at the upper 32 bits of their operand and leave the lower half of the result zero. Programs start a Newton
// iteration from them.
FunctionLowering::Value* FunctionLowering::high_word_reciprocal(Value* v, bool square_root) {
  if (!inst_->has(Mod::Ftz)) fail_unsupported(*inst_);
  llvm::Type* const f64 = b_.getDoubleTy();
  llvm::Type* const i64 = b_.getInt64Ty();
  const uint64_t high = 0xffffffff00000000ull;
  const auto flush_and_cut = [&](Value* x) -> Value* {
    Value* const bits = b_.CreateBitCast(x, i64);
    Value* const subnormal = b_.CreateICmpEQ(b_.CreateAnd(bits, 0x7ff0000000000000ull), b_.getInt64(0));
    Value* const kept = b_.CreateSelect(subnormal, b_.getInt64(0x8000000000000000ull), b_.getInt64(high));
    return b_.CreateBitCast(b_.CreateAnd(bits, kept), f64);
  };
  Value* x = flush_and_cut(v);
  if (square_root) x = b_.CreateUnaryIntrinsic(Intrinsic::sqrt, x);
  Value* const r = flush_and_cut(b_.CreateFDiv(llvm::ConstantFP::get(f64, 1.0), x));
  Value* const nan = b_.CreateBitCast(b_.getInt64(0x7fffffff00000000ull), f64);
  return b_.CreateSelect(b_.CreateFCmpUNO(r, r), nan, r);
}

// A NaN operand loses, unless .NaN asks for it; -0 is smaller than +0.
FunctionLowering::Value* FunctionLowering::min_max(const Inst& inst, Type t, llvm::ArrayRef<Value*> v) {
  llvm::Type* const type = v[0]->getType();
  const auto abs = [&](Value* x) { return inst.has(Mod::Abs) ? b_.CreateUnaryIntrinsic(Intrinsic::fabs, x) : x; };
  const std::string name = std::string(inst.op == Op::Min ? "gw.fmin." : "gw.fmax.") + std::string(ptx::name(t));
  llvm::Function* const f = m_.callee(name, type, {type, type}, Effect::Pure);
  Value* r = abs(v[0]);
  for (size_t i = 1; i < v.size(); i++) {
    Value* const b = abs(v[i]);
    Value* const chosen = b_.CreateCall(f, {r, b});
    r = inst.has(Mod::NaN) ? b_.CreateSelect(b_.CreateFCmpUNO(r, b), llvm::ConstantFP::getNaN(type), chosen) : chosen;
  }
  if (inst.has(Mod::Xorsign)) {      // the sign is the product of the signs; .abs is mandatory then
    if (v.size() != 2 || !inst.has(Mod::Abs)) fail_invalid(inst, ".xorsign needs .abs and two operands");
    Value* const sign = b_.CreateXor(b_.CreateBitCast(v[0], int_type(bits(t))), b_.CreateBitCast(v[1], int_type(bits(t))));
    Value* const with_sign = b_.CreateBinaryIntrinsic(Intrinsic::copysign, r, b_.CreateBitCast(sign, type));
    r = b_.CreateSelect(b_.CreateFCmpUNO(r, r), r, with_sign);
  }
  return r;
}

void FunctionLowering::class_test(const Inst& inst) {
  const unsigned mask = inst.has(Mod::Finite)       ? llvm::fcFinite
                        : inst.has(Mod::Infinite)   ? llvm::fcInf
                        : inst.has(Mod::Number)     ? llvm::fcFinite | llvm::fcInf
                        : inst.has(Mod::Notanumber) ? llvm::fcNan
                        : inst.has(Mod::Normal)     ? llvm::fcNormal
                        : inst.has(Mod::Subnormal)  ? llvm::fcSubnormal
                                                    : 0;
  if (!mask) fail_invalid(inst, "testp needs a test");
  Value* const v = source(1);
  result(b_.CreateIntrinsic(Intrinsic::is_fpclass, {v->getType()}, {v, b_.getInt32(mask)}));
}

// ---- cvt ----

void FunctionLowering::convert(const Inst& inst) {
  const Type to = inst.type, from = inst.type2;
  if (!is_packed(to)) {
    if (inst.ops.size() != 2) fail_unsupported(inst);
    return result(convert_value(inst, to, from, source(1)));
  }
  // cvt.rn.f16x2.f32 d, a, b: a becomes the upper half.
  if (inst.ops.size() != 3 || from != Type::F32) fail_unsupported(inst);
  Value* const upper = convert_value(inst, element(to), from, source(1));
  Value* const lower = convert_value(inst, element(to), from, read(inst.ops[2], from));
  result(pack({lower, upper}, to));
}

FunctionLowering::Value* FunctionLowering::convert_value(const Inst& inst, Type to, Type from, Value* v) {
  if (flushes(inst, from)) v = flush(v);
  if (!is_float(from) && !is_float(to)) {
    if (inst.has(Mod::Sat)) v = saturate_integer(v, from, to);
    return resize(v, bits(to), is_signed(from));
  }
  if (!is_float(to)) return float_to_int(inst, to, from, v);
  Value* r = is_float(from) ? float_to_float(inst, to, from, v) : int_to_float(inst, to, from, v);
  if (flushes(inst, to)) r = flush(r);

  // The modifiers of the result. For bf16 they work on its f32 value and convert back, exactly.
  if (!inst.has(Mod::Sat) && !inst.has(Mod::Relu) && !inst.has(Mod::Pzo) && !inst.has(Mod::Satfinite)) return r;
  const bool is_bf16 = to == Type::BF16;
  if (is_bf16) r = extend(r, to);
  llvm::Type* const t = r->getType();
  Value* const zero = llvm::ConstantFP::get(t, 0.0);
  if (inst.has(Mod::Satfinite)) {
    llvm::APFloat largest = llvm::APFloat::getLargest(is_bf16 ? llvm::APFloat::BFloat() : t->getFltSemantics());
    bool inexact;
    largest.convert(t->getFltSemantics(), llvm::APFloat::rmNearestTiesToEven, &inexact);
    Value* const limit = llvm::ConstantFP::get(m_.context, largest);
    Value* const infinite = b_.CreateFCmpOGT(b_.CreateUnaryIntrinsic(Intrinsic::fabs, r), limit);
    r = b_.CreateSelect(infinite, b_.CreateBinaryIntrinsic(Intrinsic::copysign, limit, r), r);
  }
  if (inst.has(Mod::Relu)) r = b_.CreateSelect(b_.CreateFCmpOLT(r, zero), zero, r);
  if (inst.has(Mod::Pzo)) r = b_.CreateSelect(b_.CreateFCmpOEQ(r, zero), zero, r);
  if (inst.has(Mod::Sat)) r = clamp_unit(r);
  return is_bf16 ? to_bfloat(r, Rounding::Nearest) : r;
}

// cvt.sat between integers: into the range of the destination, before the bits are cut.
FunctionLowering::Value* FunctionLowering::saturate_integer(Value* v, Type from, Type to) {
  const unsigned wide = bits(from), narrow = bits(to);
  llvm::Type* const t = v->getType();
  const auto limit = [&](Intrinsic::ID id, const llvm::APInt& value) {
    return b_.CreateBinaryIntrinsic(id, v, llvm::ConstantInt::get(t, value));
  };
  using llvm::APInt;
  if (is_signed(from) && !is_signed(to)) v = limit(Intrinsic::smax, APInt(wide, 0));  // now non-negative
  if (is_signed(from) && is_signed(to)) {
    if (narrow >= wide) return v;
    v = limit(Intrinsic::smin, APInt::getSignedMaxValue(narrow).sext(wide));
    return limit(Intrinsic::smax, APInt::getSignedMinValue(narrow).sext(wide));
  }
  const unsigned value_bits = is_signed(to) ? narrow - 1 : narrow;
  if (value_bits >= wide) return v;
  return limit(Intrinsic::umin, APInt::getLowBitsSet(wide, value_bits));
}

FunctionLowering::Value* FunctionLowering::round_to_integral(Rounding mode, Value* v) {
  const Intrinsic::ID id = mode == Rounding::Nearest ? Intrinsic::roundeven
                           : mode == Rounding::Down  ? Intrinsic::floor
                           : mode == Rounding::Up    ? Intrinsic::ceil
                                                     : Intrinsic::trunc;
  return b_.CreateUnaryIntrinsic(id, v);
}

// Out-of-range values become the nearest representable one. NaN gives 0, except 64-bit results and f64 sources: they give 1 << (bits - 1).
FunctionLowering::Value* FunctionLowering::float_to_int(const Inst& inst, Type to, Type from, Value* v) {
  if (from == Type::F16 || from == Type::BF16) v = extend(v, from);
  const Rounding mode = inst.integer_rounding();
  if (mode != Rounding::Zero && mode != Rounding::None) v = round_to_integral(mode, v);
  llvm::Type* const t = ir(to);
  Value* const r = b_.CreateIntrinsic(is_signed(to) ? Intrinsic::fptosi_sat : Intrinsic::fptoui_sat, {t, v->getType()}, {v});
  if (from != Type::F64 && bits(to) != 64) return r;
  Value* const indefinite = llvm::ConstantInt::get(t, llvm::APInt::getSignedMinValue(bits(to)));
  return b_.CreateSelect(b_.CreateFCmpUNO(v, v), indefinite, r);
}

FunctionLowering::Value* FunctionLowering::int_to_float(const Inst& inst, Type to, Type from, Value* v) {
  const Rounding mode = inst.rounding();
  if (mode == Rounding::NearestAway) fail_unsupported(inst, "rounding mode .rna");
  const bool sign = is_signed(from);
  const auto plain = [&](Value* x, llvm::Type* t) { return sign ? b_.CreateSIToFP(x, t) : b_.CreateUIToFP(x, t); };
  const unsigned source_bits = bits(from);

  if (to == Type::BF16) {
    // Through f64. A 64-bit integer first loses its low bits to a sticky one, so that it fits.
    if (source_bits == 64) {
      Value* const low = b_.CreateAnd(v, 0x7ff);
      Value* const sticky = b_.CreateSelect(b_.CreateICmpNE(low, b_.getInt64(0)), b_.getInt64(0x800), b_.getInt64(0));
      Value* const cut = b_.CreateOr(b_.CreateAnd(v, ~0x7ffull), sticky);
      Value* const magnitude = sign ? b_.CreateBinaryIntrinsic(Intrinsic::abs, v, b_.getFalse()) : v;
      v = b_.CreateSelect(b_.CreateICmpULT(magnitude, b_.getInt64(1ull << 53)), v, cut);
    }
    return to_bfloat(narrow_to_odd(plain(v, b_.getDoubleTy())), mode == Rounding::None ? Rounding::Nearest : mode);
  }
  // Exact conversions need no rounding mode.
  const unsigned precision = to == Type::F16 ? 11 : to == Type::F32 ? 24 : 53;
  if (!is_directed(mode) || source_bits <= precision) {
    if (to != Type::F16) return plain(v, ir(to));
    // Integers that f32 cannot hold exactly are beyond the range of f16 anyway.
    return b_.CreateFPTrunc(plain(v, b_.getFloatTy()), b_.getHalfTy());
  }
  const std::string name = std::string("gw.rnd.cvt.") + mode_name(mode) + "." + std::string(ptx::name(to)) + "." + std::string(ptx::name(from));
  return b_.CreateCall(m_.callee(name, ir(to), {v->getType()}, Effect::Pure), {v});
}

FunctionLowering::Value* FunctionLowering::float_to_float(const Inst& inst, Type to, Type from, Value* v) {
  const Rounding integral = inst.integer_rounding();
  if (integral != Rounding::None) {  // cvt.rni.f32.f32
    if (from == Type::BF16) return to_bfloat(round_to_integral(integral, extend(v, from)), Rounding::Nearest);
    if (from != to) fail_unsupported(inst);
    return round_to_integral(integral, v);
  }
  if (from == to) return v;
  const Rounding mode = inst.rounding() == Rounding::None ? Rounding::Nearest : inst.rounding();
  if (mode == Rounding::NearestAway) fail_unsupported(inst, "rounding mode .rna");
  if (from == Type::BF16) {
    v = extend(v, from), from = Type::F32;
    if (to == from) return v;
  }
  if (to == Type::BF16) {
    if (from == Type::F16) v = extend(v, from);
    return to_bfloat(from == Type::F64 ? narrow_to_odd(v) : v, mode);
  }
  if (bits(to) > bits(from)) return b_.CreateFPExt(v, ir(to));
  if (is_directed(mode)) {
    const std::string name = std::string("gw.rnd.cvt.") + mode_name(mode) + "." + std::string(ptx::name(to)) + "." + std::string(ptx::name(from));
    return b_.CreateCall(m_.callee(name, ir(to), {v->getType()}, Effect::Pure), {v});
  }
  if (to == Type::F16 && from == Type::F64) v = narrow_to_odd(v);
  return b_.CreateFPTrunc(v, ir(to));
}

}  // namespace gw::ptx
