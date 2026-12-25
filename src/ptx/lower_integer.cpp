// Integer arithmetic, logic, comparison and selection. Every operation is total: where C or LLVM has undefined behaviour, the result PTX
// documents (or, where it documents none, what the hardware gives) is made explicit.
#include "ptx/lower.h"

namespace gw::ptx {

using Kind = Operand::Kind;
using llvm::Intrinsic::ID;
namespace Intrinsic = llvm::Intrinsic;

FunctionLowering::Value* FunctionLowering::resize(Value* v, unsigned to, bool is_signed) {
  llvm::Type* const t = int_type(to);
  return is_signed ? b_.CreateSExtOrTrunc(v, t) : b_.CreateZExtOrTrunc(v, t);
}

FunctionLowering::Value* FunctionLowering::shift_left(Value* v, Value* amount) {
  const unsigned bits = width(v);
  if (const auto* c = llvm::dyn_cast<llvm::ConstantInt>(amount)) {
    return c->getZExtValue() < bits ? b_.CreateShl(v, c->getZExtValue()) : constant(v->getType(), 0);
  }
  Value* const in_range = b_.CreateICmpULT(amount, constant(amount->getType(), bits));
  return b_.CreateSelect(in_range, b_.CreateShl(v, in_range_amount(amount, bits)), constant(v->getType(), 0));
}

FunctionLowering::Value* FunctionLowering::shift_right(Value* v, Value* amount, bool arithmetic) {
  const unsigned bits = width(v);
  if (const auto* c = llvm::dyn_cast<llvm::ConstantInt>(amount)) {
    const uint64_t n = c->getZExtValue();
    if (arithmetic) return b_.CreateAShr(v, std::min<uint64_t>(n, bits - 1));
    return n < bits ? b_.CreateLShr(v, n) : constant(v->getType(), 0);
  }
  if (arithmetic) {
    Value* const clamped = b_.CreateBinaryIntrinsic(Intrinsic::umin, amount, constant(amount->getType(), bits - 1));
    return b_.CreateAShr(v, resize(clamped, bits, false));
  }
  Value* const in_range = b_.CreateICmpULT(amount, constant(amount->getType(), bits));
  return b_.CreateSelect(in_range, b_.CreateLShr(v, in_range_amount(amount, bits)), constant(v->getType(), 0));
}

// The amount of a shift whose result is discarded when the amount is out of range. An unmasked amount would make it poison, which a select stops, but
// which other passes may turn into a wrong "fact" about the amount.
FunctionLowering::Value* FunctionLowering::in_range_amount(Value* amount, unsigned bits) {
  return resize(b_.CreateAnd(amount, constant(amount->getType(), bits - 1)), bits, false);
}

// ---- add, sub, mul, min, max, abs, neg, sad ----

FunctionLowering::Value* FunctionLowering::integer_operation(const Inst& inst, Type type, Value* a, Value* b) {
  const bool sign = is_signed(type);
  switch (inst.op) {
    case Op::Add:
      if (inst.has(Mod::Sat)) return b_.CreateBinaryIntrinsic(sign ? Intrinsic::sadd_sat : Intrinsic::uadd_sat, a, b);
      return b_.CreateAdd(a, b);
    case Op::Sub:
      if (inst.has(Mod::Sat)) return b_.CreateBinaryIntrinsic(sign ? Intrinsic::ssub_sat : Intrinsic::usub_sat, a, b);
      return b_.CreateSub(a, b);
    case Op::Min: case Op::Max: {
      const bool is_min = inst.op == Op::Min;
      const Intrinsic::ID id = is_min ? (sign ? Intrinsic::smin : Intrinsic::umin) : (sign ? Intrinsic::smax : Intrinsic::umax);
      Value* const r = b_.CreateBinaryIntrinsic(id, a, b);
      return sign && inst.has(Mod::Relu) ? b_.CreateBinaryIntrinsic(Intrinsic::smax, r, constant(r->getType(), 0)) : r;
    }
    default: fail_unsupported(inst);
  }
}

void FunctionLowering::set_carry(Value* carry) {
  if (!inst_->has(Mod::Cc)) return;
  if (select_) carry = b_.CreateSelect(select_, carry, b_.CreateLoad(int_type(1), carry_));
  b_.CreateStore(carry, carry_);
}

void FunctionLowering::integer(const Inst& inst) {
  const Type t = inst.type;
  if (is_packed(t)) {
    if (inst.ops.size() > 3) fail_unsupported(inst);
    Value* const a = source(1);
    Value* const b = source(2);
    std::vector<Value*> r;
    for (unsigned i = 0; i < lanes(t); i++) r.push_back(integer_operation(inst, element(t), extract(a, t, i), extract(b, t, i)));
    return result(pack(r, t));
  }
  Value* const a = source(1);
  switch (inst.op) {
    case Op::Mul: return multiply_add(inst);
    case Op::Abs: return result(b_.CreateBinaryIntrinsic(Intrinsic::abs, a, b_.getFalse()));
    case Op::Neg: return result(b_.CreateNeg(a));
    case Op::Sad: {                  // c + |a - b|
      Value* const b = source(2);
      const bool sign = is_signed(t);
      Value* const high = b_.CreateBinaryIntrinsic(sign ? Intrinsic::smax : Intrinsic::umax, a, b);
      Value* const low = b_.CreateBinaryIntrinsic(sign ? Intrinsic::smin : Intrinsic::umin, a, b);
      return result(b_.CreateAdd(source(3), b_.CreateSub(high, low)));
    }
    default: break;
  }
  Value* const b = source(2);
  Value* r = integer_operation(inst, t, a, b);
  if (inst.ops.size() > 3) r = integer_operation(inst, t, r, source(3));  // three-way min and max
  if (inst.op == Op::Add) set_carry(b_.CreateICmpULT(r, a));
  if (inst.op == Op::Sub) set_carry(b_.CreateICmpULT(a, b));              // the carry flag of a subtraction is a borrow
  result(r);
}

// addc, subc, madc: with the carry of the previous instruction.
void FunctionLowering::carry_arithmetic(const Inst& inst) {
  const unsigned bits = ptx::bits(inst.type);
  llvm::Type* const wide = int_type(bits + 2);
  const auto extend = [&](Value* v) { return b_.CreateZExt(v, wide); };
  Value* const carry = extend(b_.CreateLoad(int_type(1), carry_));
  Value* r;
  if (inst.op == Op::Subc) {
    r = b_.CreateSub(extend(source(1)), b_.CreateAdd(extend(source(2)), carry));
  } else {
    Value* const a = inst.op == Op::Madc ? product_half(inst) : source(1);
    r = b_.CreateAdd(b_.CreateAdd(extend(a), extend(source(inst.op == Op::Madc ? 3 : 2))), carry);
  }
  set_carry(b_.CreateTrunc(b_.CreateLShr(r, bits), int_type(1)));
  result(b_.CreateTrunc(r, int_type(bits)));
}

// The low or high half of a * b.
FunctionLowering::Value* FunctionLowering::product_half(const Inst& inst) {
  Value* const a = source(1);
  Value* const b = source(2);
  if (!inst.has(Mod::Hi)) return b_.CreateMul(a, b);
  const unsigned bits = width(a);
  const bool sign = is_signed(inst.type);
  Value* const p = b_.CreateMul(resize(a, 2 * bits, sign), resize(b, 2 * bits, sign));
  return b_.CreateTrunc(b_.CreateLShr(p, bits), a->getType());
}

void FunctionLowering::multiply_add(const Inst& inst) {
  const bool sign = is_signed(inst.type);
  const bool adds = inst.op == Op::Mad || inst.op == Op::Mad24;
  Value* p;
  if (inst.op == Op::Mul24 || inst.op == Op::Mad24) {
    // 24-bit operands; .hi are bits 47..16 of the 48-bit product, .lo bits 31..0
    const auto low24 = [&](Value* v) -> Value* { return sign ? b_.CreateAShr(b_.CreateShl(v, 8), 8) : b_.CreateAnd(v, 0xffffff); };
    Value* const a = resize(low24(source(1)), 64, sign);
    Value* const b = resize(low24(source(2)), 64, sign);
    p = b_.CreateMul(a, b);
    p = b_.CreateTrunc(inst.has(Mod::Hi) ? b_.CreateLShr(p, 16) : p, int_type(32));
  } else if (inst.has(Mod::Wide)) {
    // The product of two n-bit numbers fits into 2n bits.
    const unsigned bits = 2 * ptx::bits(inst.type);
    if (bits > 64) fail_unsupported(inst);
    p = b_.CreateMul(resize(source(1), bits, sign), resize(source(2), bits, sign), "", !sign, sign);
  } else {
    p = product_half(inst);
  }
  if (adds) {
    Value* const c = source(3);
    if (inst.has(Mod::Sat)) {
      p = b_.CreateBinaryIntrinsic(sign ? Intrinsic::sadd_sat : Intrinsic::uadd_sat, p, c);
    } else {
      p = b_.CreateAdd(p, c);
      set_carry(b_.CreateICmpULT(p, c));
    }
  }
  result(p);
}

// Division by zero gives all ones, the remainder is then the dividend. INT_MIN / -1 wraps. None of these may reach the machine's division: it traps.
void FunctionLowering::divide(const Inst& inst) {
  Value* const a = source(1);
  Value* const b = source(2);
  llvm::Type* const t = a->getType();
  const bool sign = is_signed(inst.type);
  Value* const by_zero = b_.CreateICmpEQ(b, constant(t, 0));
  Value* unsafe = by_zero;
  if (sign) {
    Value* const smallest = llvm::ConstantInt::get(t, llvm::APInt::getSignedMinValue(width(a)));
    unsafe = b_.CreateOr(by_zero, b_.CreateAnd(b_.CreateICmpEQ(a, smallest), b_.CreateICmpEQ(b, constant(t, -1))));
  }
  Value* const divisor = b_.CreateSelect(unsafe, constant(t, 1), b);  // INT_MIN / 1 and INT_MIN % 1 are what INT_MIN / -1 should give
  if (inst.op == Op::Div) {
    Value* const q = sign ? b_.CreateSDiv(a, divisor) : b_.CreateUDiv(a, divisor);
    result(b_.CreateSelect(by_zero, constant(t, -1), q));
  } else {
    Value* const r = sign ? b_.CreateSRem(a, divisor) : b_.CreateURem(a, divisor);
    result(b_.CreateSelect(by_zero, a, r));
  }
}

// ---- bits ----

void FunctionLowering::count_bits(const Inst& inst) {
  Value* v = source(1);
  llvm::Type* const t = v->getType();
  const unsigned bits = width(v);
  switch (inst.op) {
    case Op::Popc: return result(resize(b_.CreateUnaryIntrinsic(Intrinsic::ctpop, v), 32, false));
    case Op::Clz: return result(resize(b_.CreateBinaryIntrinsic(Intrinsic::ctlz, v, b_.getFalse()), 32, false));
    case Op::Brev: return result(b_.CreateUnaryIntrinsic(Intrinsic::bitreverse, v));
    default: break;
  }
  // bfind: position of the highest bit that differs from the sign; all ones if there is none
  if (is_signed(inst.type)) v = b_.CreateXor(v, b_.CreateAShr(v, bits - 1));
  Value* const zeros = resize(b_.CreateBinaryIntrinsic(Intrinsic::ctlz, v, b_.getFalse()), 32, false);
  Value* const position = inst.has(Mod::Shiftamt) ? zeros : b_.CreateSub(b_.getInt32(bits - 1), zeros);
  result(b_.CreateSelect(b_.CreateICmpEQ(v, constant(t, 0)), b_.getInt32(~0u), position));
}

// fns: position of the |offset|-th set bit, counted from bit `base` upwards, or downwards if offset is negative.
void FunctionLowering::find_nth_set(const Inst& inst) {
  Value* const mask = source(1);
  Value* const given_base = source(2);
  Value* const base = b_.CreateAnd(given_base, 31);
  Value* const offset = source(3);
  Value* const zero = b_.getInt32(0);
  Value* const down = b_.CreateICmpSLT(offset, zero);
  // Mirror the mask for the downward direction, then drop the bits before the start.
  Value* bits = b_.CreateSelect(down, b_.CreateUnaryIntrinsic(Intrinsic::bitreverse, mask), mask);
  Value* const start = b_.CreateSelect(down, b_.CreateSub(b_.getInt32(31), base), base);
  bits = b_.CreateAnd(bits, b_.CreateShl(b_.getInt32(~0u), start));
  // offset 0 asks whether bit `base` itself is set
  bits = b_.CreateSelect(b_.CreateICmpEQ(offset, zero), b_.CreateAnd(bits, b_.CreateShl(b_.getInt32(1), start)), bits);
  Value* const magnitude = b_.CreateBinaryIntrinsic(Intrinsic::abs, offset, b_.getFalse());
  Value* const rank = b_.CreateSelect(b_.CreateICmpEQ(offset, zero), zero, b_.CreateSub(magnitude, b_.getInt32(1)));  // 0-based
  // Binary search over popcounts: is the wanted bit in the lower half of the remaining field?
  Value* position = zero;
  Value* left = rank;
  for (unsigned half = 16; half > 0; half /= 2) {
    Value* const field = b_.CreateAnd(b_.CreateLShr(bits, position), (1ull << half) - 1);
    Value* const count = b_.CreateUnaryIntrinsic(Intrinsic::ctpop, field);
    Value* const upper = b_.CreateICmpUGE(left, count);
    left = b_.CreateSelect(upper, b_.CreateSub(left, count), left);
    position = b_.CreateSelect(upper, b_.CreateAdd(position, b_.getInt32(half)), position);
  }
  Value* found = b_.CreateICmpULT(rank, b_.CreateUnaryIntrinsic(Intrinsic::ctpop, bits));
  found = b_.CreateAnd(found, b_.CreateICmpULT(given_base, b_.getInt32(32)));  // the search does not even start
  Value* const place = b_.CreateSelect(down, b_.CreateSub(b_.getInt32(31), position), position);
  result(b_.CreateSelect(found, place, b_.getInt32(~0u)));
}

void FunctionLowering::bit_field(const Inst& inst) {
  const auto smaller = [&](Value* v, unsigned limit) { return b_.CreateBinaryIntrinsic(Intrinsic::umin, v, b_.getInt32(limit)); };
  const bool sign = is_signed(inst.type);
  const unsigned bits = ptx::bits(inst.type);
  llvm::Type* const t = int_type(bits);
  Value* const ones = constant(t, -1);
  const auto low_ones = [&](Value* n) { return b_.CreateNot(shift_left(ones, n)); };  // n <= bits
  switch (inst.op) {
    case Op::Bfe: {
      Value* const position = b_.CreateAnd(source(2), 255);
      Value* const length = b_.CreateAnd(source(3), 255);
      Value* const field = shift_right(source(1), position, sign);
      Value* const n = smaller(length, bits);
      if (!sign) return result(b_.CreateAnd(field, low_ones(n)));
      // Move the top bit of the field to the top of the word and back. A field that reaches beyond the word ends in copies of the sign, which
      // the arithmetic shift above has already provided.
      Value* const unused = b_.CreateSub(b_.getInt32(bits), n);
      Value* const extended = shift_right(shift_left(field, unused), unused, true);
      return result(b_.CreateSelect(b_.CreateICmpEQ(length, b_.getInt32(0)), constant(t, 0), extended));
    }
    case Op::Bfi: {
      Value* const position = b_.CreateAnd(source(3), 255);
      Value* const length = smaller(b_.CreateAnd(source(4), 255), bits);
      Value* const mask = shift_left(low_ones(length), position);
      Value* const inserted = b_.CreateAnd(shift_left(source(1), position), mask);
      return result(b_.CreateOr(inserted, b_.CreateAnd(source(2), b_.CreateNot(mask))));
    }
    case Op::Bmsk: {                 // .wrap: modulo 32, .clamp: at most 32
      const auto limit = [&](Value* v) { return inst.has(Mod::Clamp) ? smaller(v, 32) : b_.CreateAnd(v, 31); };
      Value* const position = limit(source(1));
      return result(shift_left(low_ones(limit(source(2))), position));
    }
    default: {                       // szext: keep n low bits, extend
      Value* const n = inst.has(Mod::Clamp) ? smaller(source(2), 32) : b_.CreateAnd(source(2), 31);
      Value* const unused = b_.CreateSub(b_.getInt32(32), n);
      Value* const extended = shift_right(shift_left(source(1), unused), unused, sign);
      return result(b_.CreateSelect(b_.CreateICmpEQ(n, b_.getInt32(0)), b_.getInt32(0), extended));
    }
  }
}

// dp4a: c + the products of four bytes. dp2a: c + the products of two halfwords of a with the two low or high bytes of b.
void FunctionLowering::dot_product(const Inst& inst) {
  Value* const a = source(1);
  Value* const b = source(2);
  const bool bytes_of_a = inst.op == Op::Dp4a;
  const auto field = [&](Value* v, unsigned i, unsigned bits, bool sign) {
    return resize(b_.CreateTrunc(b_.CreateLShr(v, i * bits), int_type(bits)), 32, sign);
  };
  const unsigned n = bytes_of_a ? 4 : 2;
  const unsigned first = !bytes_of_a && inst.has(Mod::Hi) ? 2 : 0;
  Value* sum = source(3);
  for (unsigned i = 0; i < n; i++) {
    Value* const x = field(a, i, bytes_of_a ? 8 : 16, is_signed(inst.type));
    Value* const y = field(b, first + i, 8, is_signed(inst.type2));
    sum = b_.CreateAdd(sum, b_.CreateMul(x, y));
  }
  result(sum);
}

// Carry-less product, bit by bit. Rare enough not to deserve pclmulqdq.
void FunctionLowering::carryless_multiply(const Inst& inst) {
  Value* const a = source(1);
  Value* const b = source(2);
  Value* r = source(3);
  const bool high = inst.has(Mod::Hi);
  for (unsigned i = high ? 1 : 0; i < 64; i++) {
    Value* const bit = b_.CreateTrunc(b_.CreateLShr(a, i), int_type(1));
    Value* const part = high ? b_.CreateLShr(b, 64 - i) : b_.CreateShl(b, i);
    r = b_.CreateXor(r, b_.CreateSelect(bit, part, b_.getInt64(0)));
  }
  result(r);
}

// Bytes 0-3 are those of a, 4-7 those of b. Without a mode, c has a selector of four bits per result byte, whose top bit asks for the sign
// of the byte, eight times. The modes derive the selectors from the two low bits of c.
void FunctionLowering::permute_bytes(const Inst& inst) {
  static constexpr Mod kModes[] = {Mod::F4e, Mod::B4e, Mod::Rc8, Mod::Ecl, Mod::Ecr, Mod::Rc16};
  static constexpr uint16_t kSelectors[][4] = {  // PTX ISA 9.7.10.7, one hexadecimal digit per result byte, byte 3 first
      {0x3210, 0x4321, 0x5432, 0x6543}, {0x5670, 0x6701, 0x7012, 0x0123}, {0x0000, 0x1111, 0x2222, 0x3333},
      {0x3210, 0x3211, 0x3222, 0x3333}, {0x0000, 0x1110, 0x2210, 0x3210}, {0x1010, 0x3232, 0x1010, 0x3232}};
  Value* control = source(3);
  for (size_t m = 0; m < std::size(kModes); m++) {
    if (!inst.has(kModes[m])) continue;
    Value* const c = b_.CreateAnd(control, 3);
    Value* chosen = b_.getInt32(kSelectors[m][0]);
    for (uint32_t i = 1; i < 4; i++) chosen = b_.CreateSelect(b_.CreateICmpEQ(c, b_.getInt32(i)), b_.getInt32(kSelectors[m][i]), chosen);
    control = chosen;
    break;
  }
  Value* const all = b_.CreateOr(b_.CreateShl(resize(source(2), 64, false), 32), resize(source(1), 64, false));
  Value* r = b_.getInt32(0);
  for (unsigned i = 0; i < 4; i++) {
    Value* const selector = b_.CreateLShr(control, 4 * i);
    Value* const shift = b_.CreateShl(b_.CreateAnd(selector, 7), 3);
    Value* byte = b_.CreateTrunc(b_.CreateLShr(all, resize(shift, 64, false)), int_type(8));
    Value* const wants_sign = b_.CreateICmpNE(b_.CreateAnd(selector, 8), b_.getInt32(0));
    byte = b_.CreateSelect(wants_sign, b_.CreateAShr(byte, 7), byte);
    r = b_.CreateOr(r, b_.CreateShl(resize(byte, 32, false), 8 * i));
  }
  result(r);
}

// ---- logic ----

void FunctionLowering::logic(const Inst& inst) {
  Value* const a = source(1);
  switch (inst.op) {
    case Op::And: return result(b_.CreateAnd(a, source(2)));
    case Op::Or: return result(b_.CreateOr(a, source(2)));
    case Op::Xor: return result(b_.CreateXor(a, source(2)));
    case Op::Not: return result(b_.CreateNot(a));
    case Op::Cnot: return result(b_.CreateZExt(b_.CreateICmpEQ(a, constant(a->getType(), 0)), a->getType()));
    case Op::Shl: return result(shift_left(a, source(2)));
    default: return result(shift_right(a, source(2), is_signed(inst.type)));
  }
}

// lop3: bit 4*a + 2*b + c of the table, for every bit position.
void FunctionLowering::lut(const Inst& inst) {
  if (!inst.ops[4].is(Kind::Int)) fail_invalid(inst, "the table of lop3 must be a constant");
  const uint32_t table = uint32_t(inst.ops[4].imm) & 255;
  Value* const a = source(1);
  Value* const b = source(2);
  Value* const c = source(3);
  Value* const zero = b_.getInt32(0);
  // Four functions of c, chosen by a and b. The common tables collapse to one or two operations.
  const auto of_c = [&](uint32_t two) -> Value* {
    return two == 0 ? zero : two == 3 ? b_.getInt32(~0u) : two == 2 ? c : b_.CreateNot(c);
  };
  const auto mux = [&](Value* s, Value* on, Value* off) -> Value* {
    if (on == off) return on;
    const auto is = [](Value* v, bool ones) {
      const auto* k = llvm::dyn_cast<llvm::ConstantInt>(v);
      return k && (ones ? k->isMinusOne() : k->isZero());
    };
    if (is(on, true) && is(off, false)) return s;
    if (is(on, false) && is(off, true)) return b_.CreateNot(s);
    if (is(off, false)) return b_.CreateAnd(s, on);
    if (is(on, true)) return b_.CreateOr(s, off);
    if (is(on, false)) return b_.CreateAnd(b_.CreateNot(s), off);
    if (is(off, true)) return b_.CreateOr(b_.CreateNot(s), on);
    return b_.CreateXor(off, b_.CreateAnd(s, b_.CreateXor(on, off)));
  };
  const auto of_bc = [&](uint32_t four) -> Value* {
    if (four == 0b0110) return b_.CreateXor(b, c);
    if (four == 0b1001) return b_.CreateNot(b_.CreateXor(b, c));
    return mux(b, of_c(four >> 2 & 3), of_c(four & 3));
  };
  const uint32_t with_a = table >> 4, without_a = table & 15;
  Value* const r = with_a == (~without_a & 15) ? b_.CreateXor(a, of_bc(without_a)) : mux(a, of_bc(with_a), of_bc(without_a));
  result(r);
  if (inst.combine() != Combine::None) {
    if (inst.ops.size() < 6 || inst.dest2 < 0) fail_invalid(inst, "lop3 with a predicate needs d|p and six operands");
    write_register(inst.dest2, combine(inst.combine(), b_.CreateICmpNE(r, zero), source(5)), Type::Pred);
  }
}

// shf.l: the upper word of [b:a] << n. shf.r: the lower word of [b:a] >> n.
void FunctionLowering::funnel_shift(const Inst& inst) {
  Value* const a = source(1);
  Value* const b = source(2);
  Value* const n = source(3);
  const bool left = inst.has(Mod::Left);
  Value* r = b_.CreateIntrinsic(left ? Intrinsic::fshl : Intrinsic::fshr, {n->getType()}, {b, a, n});  // the amount modulo 32
  if (inst.has(Mod::Clamp)) r = b_.CreateSelect(b_.CreateICmpUGE(n, b_.getInt32(32)), left ? a : b, r);
  result(r);
}

// ---- comparison and selection ----

FunctionLowering::Value* FunctionLowering::combine(Combine op, Value* a, Value* b) {
  switch (op) {
    case Combine::And: return b_.CreateAnd(a, b);
    case Combine::Or: return b_.CreateOr(a, b);
    case Combine::Xor: return b_.CreateXor(a, b);
    case Combine::None: break;
  }
  return a;
}

FunctionLowering::Value* FunctionLowering::comparison(Compare op, Type type, Value* a, Value* b) {
  using P = llvm::CmpInst::Predicate;
  if (is_float(type)) {
    if (type == Type::BF16) a = extend(a, type), b = extend(b, type);
    static constexpr P kFloat[] = {P::FCMP_OEQ, P::FCMP_ONE, P::FCMP_OLT, P::FCMP_OLE, P::FCMP_OGT, P::FCMP_OGE, P::FCMP_UEQ,
                                   P::FCMP_UNE, P::FCMP_ULT, P::FCMP_ULE, P::FCMP_UGT, P::FCMP_UGE, P::FCMP_ORD, P::FCMP_UNO};
    return b_.CreateFCmp(kFloat[size_t(op)], a, b);
  }
  const bool sign = is_signed(type);
  switch (op) {
    case Compare::Eq: return b_.CreateICmpEQ(a, b);
    case Compare::Ne: return b_.CreateICmpNE(a, b);
    case Compare::Lt: return sign ? b_.CreateICmpSLT(a, b) : b_.CreateICmpULT(a, b);
    case Compare::Le: return sign ? b_.CreateICmpSLE(a, b) : b_.CreateICmpULE(a, b);
    case Compare::Gt: return sign ? b_.CreateICmpSGT(a, b) : b_.CreateICmpUGT(a, b);
    case Compare::Ge: return sign ? b_.CreateICmpSGE(a, b) : b_.CreateICmpUGE(a, b);
    default: fail_invalid(*inst_, "an unordered comparison of integers");
  }
}

void FunctionLowering::compare(const Inst& inst) {
  const Type t = source_type(inst, 1);
  const auto operand = [&](size_t i) { Value* const v = source(i); return flushes(inst, t) ? flush(v) : v; };
  const bool combines = inst.combine() != Combine::None;
  if (combines != (inst.ops.size() > 3)) fail_invalid(inst, "a combined comparison has four operands");

  if (is_packed(t)) {                // setp.f16x2 p|q: p is about the lower elements, q about the upper ones
    Value* const a = source(1);
    Value* const b = source(2);
    for (unsigned i = 0; i < 2; i++) {
      Value* v = comparison(inst.compare(), element(t), extract(a, t, i), extract(b, t, i));
      if (combines) v = combine(inst.combine(), v, source(3));
      if (i == 0) result(v);
      else if (inst.dest2 >= 0) write_register(inst.dest2, v, Type::Pred);
    }
    return;
  }
  Value* const holds = comparison(inst.compare(), t, operand(1), operand(2));
  Value* const c = combines ? source(3) : nullptr;
  Value* const r = combine(inst.combine(), holds, c);
  if (inst.op == Op::Set) {          // all ones or 1.0
    const Type d = inst.type;
    return result(is_float(d) ? b_.CreateUIToFP(r, ir(d)) : b_.CreateSExt(r, ir(d)));
  }
  Value* const other = inst.dest2 >= 0 ? combine(inst.combine(), b_.CreateNot(holds), c) : nullptr;  // before p is written: q may use it
  result(r);
  if (other) write_register(inst.dest2, other, Type::Pred);
}

void FunctionLowering::select(const Inst& inst) {
  Value* condition;
  if (inst.op == Op::Selp) {
    condition = source(3);
  } else if (inst.type2 == Type::F32) {  // slct: c >= 0 ? a : b, where NaN is not >= 0
    Value* const c = inst.has(Mod::Ftz) ? flush(source(3)) : source(3);
    condition = b_.CreateFCmpOGE(c, llvm::ConstantFP::get(c->getType(), 0.0));
  } else {
    condition = b_.CreateICmpSGE(source(3), b_.getInt32(0));
  }
  result(b_.CreateSelect(condition, source(1), source(2)));
}

void FunctionLowering::move(const Inst& inst) {
  const Operand& to = inst.ops[0];
  const Operand& from = inst.ops[1];
  // mov.v4 and the packing moves: mov.b32 {%rs0, %rs1}, %r0
  if (inst.vec > 1) {
    if (to.elems.size() != inst.vec || from.elems.size() != inst.vec) fail_invalid(inst, "vectors of different sizes");
    std::vector<Value*> v;
    for (const Operand& e : from.elems) v.push_back(read(e, inst.type));
    for (size_t i = 0; i < v.size(); i++) write(to.elems[i], v[i], inst.type);
    return;
  }
  if (to.is(Kind::Vector) || from.is(Kind::Vector)) {
    const size_t n = to.is(Kind::Vector) ? to.elems.size() : from.elems.size();
    const unsigned bits = ptx::bits(inst.type);
    if (n == 0 || bits % n || bits / n < 8 || (to.is(Kind::Vector) && from.is(Kind::Vector))) fail_invalid(inst, "malformed vector move");
    const Type part = bit_type(unsigned(bits / n));
    if (to.is(Kind::Vector)) {
      Value* const v = convert_bits(read(from, bit_type(bits)), int_type(bits));
      for (size_t i = 0; i < n; i++) write(to.elems[i], b_.CreateTrunc(b_.CreateLShr(v, i * bits / n), ir(part)), part);
    } else {
      Value* v = constant(int_type(bits), 0);
      for (size_t i = 0; i < n; i++) v = b_.CreateOr(v, b_.CreateShl(resize(read(from.elems[i], part), bits, false), i * bits / n));
      write(to, convert_bits(v, ir(inst.type)), inst.type);
    }
    return;
  }
  // Between registers of the same width the bits move in whatever type the source is kept in.
  if (from.is(Kind::Reg) && to.is(Kind::Reg) && inst.type != Type::Pred && f_.regs[size_t(from.reg)] != Type::Pred &&
      f_.regs[size_t(to.reg)] != Type::Pred && bits(f_.regs[size_t(from.reg)]) == bits(inst.type) &&
      bits(f_.regs[size_t(to.reg)]) == bits(inst.type)) {
    Value* const v = b_.CreateLoad(slot(from.reg)->getAllocatedType(), slot(from.reg));
    return write(to, v, inst.type);
  }
  result(source(1));
}

}  // namespace gw::ptx
