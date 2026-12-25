// See scalar.h.
#include "lift/scalar.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Operator.h>

#include <cmath>

#include "base/kernel_ir.h"

namespace gw::lift {

using namespace llvm;

Ty type_of(const Type* t) {
  if (t->isFloatTy()) return Ty::F32;
  if (t->isDoubleTy()) return Ty::F64;
  if (t->isHalfTy()) return Ty::F16;
  if (t->isPointerTy()) return Ty::I64;
  if (t->isIntegerTy(1)) return Ty::I1;
  if (t->isIntegerTy(8)) return Ty::I8;
  if (t->isIntegerTy(16)) return Ty::I16;
  if (t->isIntegerTy(32)) return Ty::I32;
  if (t->isIntegerTy(64)) return Ty::I64;
  throw Refusal("a value of vector, aggregate or unusual integer type");
}
E as_integer(E e) { return is_float(e->ty) || e->k == Kind::Int || e->ty == Ty::I1 ? e : make_int(poly_of(e), e->ty); }
static E atom(Op op, Ty ty, std::vector<E> a) { return as_integer(make_op(op, ty, std::move(a))); }

E constant_value(const Constant* c) {
  const Ty ty = type_of(c->getType());
  if (const auto* i = dyn_cast<ConstantInt>(c)) return ty == Ty::I1 ? (i->isZero() ? make_false() : make_true()) : make_int(constant(i->getSExtValue()), ty);
  if (const auto* f = dyn_cast<ConstantFP>(c)) {
    if (f->isNaN()) return make_unknown(ty, "NaN constant");
    APFloat v = f->getValueAPF();
    bool inexact;
    v.convert(APFloat::IEEEdouble(), APFloat::rmNearestTiesToEven, &inexact);
    return make_float(v.convertToDouble(), ty);
  }
  if (isa<ConstantPointerNull>(c)) return make_int(Poly(), Ty::I64);
  if (isa<UndefValue>(c)) return ty == Ty::I1 ? make_false() : is_float(ty) ? make_float(0, ty) : make_int(Poly(), ty);  // any value will do
  throw Refusal(isa<GlobalValue>(c) ? "address of a module variable" : "constant expression");
}

// ---- integers -------------------------------------------------------------------------------------------------------------------------------------

static E folded_integers(unsigned opcode, Ty ty, int64_t x, int64_t y) {
  const int bits = bits_of(ty);
  const uint64_t mask = bits < 64 ? (uint64_t(1) << bits) - 1 : ~uint64_t(0), u = uint64_t(x) & mask, v = uint64_t(y) & mask;
  const int64_t su = sign_extended(int64_t(u), bits), sv = sign_extended(int64_t(v), bits);
  const bool shift = v < uint64_t(bits), divide = v != 0, signed_divide = v != 0 && sv != -1;
  const auto result = [&](bool defined, uint64_t r) {
    return defined ? make_int(constant(sign_extended(int64_t(r & mask), bits)), ty) : make_unknown(ty, "an operation without a defined result");
  };
  switch (opcode) {
    case Instruction::Add: return result(true, u + v);
    case Instruction::Sub: return result(true, u - v);
    case Instruction::Mul: return result(true, u * v);
    case Instruction::And: return result(true, u & v);
    case Instruction::Or: return result(true, u | v);
    case Instruction::Xor: return result(true, u ^ v);
    case Instruction::Shl: return result(shift, shift ? u << v : 0);
    case Instruction::LShr: return result(shift, shift ? u >> v : 0);
    case Instruction::AShr: return result(shift, shift ? uint64_t(su >> v) : 0);
    case Instruction::UDiv: return result(divide, divide ? u / v : 0);
    case Instruction::URem: return result(divide, divide ? u % v : 0);
    case Instruction::SDiv: return result(signed_divide, signed_divide ? uint64_t(su / sv) : 0);
    case Instruction::SRem: return result(signed_divide, signed_divide ? uint64_t(su % sv) : 0);
    default: return make_unknown(ty, "integer operation");
  }
}
// A shift by `bits` or more has no value in LLVM IR. Lowering guards such shifts: select(count < bits, x << count, 0). Is every use of I such a select?
static bool guarded_shift(const Instruction* I, unsigned bits) {
  for (const User* u : I->users()) {
    const auto* s = dyn_cast<SelectInst>(u);
    const auto* c = s ? dyn_cast<ICmpInst>(s->getCondition()) : nullptr;
    const auto* limit = c && c->getOperand(0) == I->getOperand(1) ? dyn_cast<ConstantInt>(c->getOperand(1)) : nullptr;
    if (!limit || limit->getValue().ugt(bits)) return false;
    const bool taken = s->getTrueValue() == I, other = s->getFalseValue() == I;
    const uint64_t n = limit->getZExtValue();
    const auto p = c->getPredicate();
    const bool below = p == CmpInst::ICMP_ULT || (p == CmpInst::ICMP_ULE && n < bits), above = p == CmpInst::ICMP_UGE || (p == CmpInst::ICMP_UGT && n < bits);
    if (taken == other || !(taken ? below : above)) return false;
  }
  return true;
}
static bool is_power_of_two(int64_t c) { return c > 0 && (c & (c - 1)) == 0; }
static Poly multiple_below(const Poly& x, int64_t c) { return floor_div(x, c) * c; }  // the largest multiple of c that is <= x

// x & c. The low bits of a value are the same for every representative modulo 2^bits, so none of this needs a range.
static E and_constant(E a, E b, Ty ty, const Poly& x, int64_t c) {
  const int bits = bits_of(ty);
  if (c == 0) return b;
  if (c == -1) return a;
  if (is_power_of_two(c + 1)) return make_int(x - multiple_below(x, c + 1), ty);
  if (c < 0 && is_power_of_two(-c)) return make_int(multiple_below(x, -c), ty);
  if (bits < 64)
    if (const int64_t cleared = ~c & ((int64_t(1) << bits) - 1); is_power_of_two(cleared + 1)) return make_int(multiple_below(x, cleared + 1), ty);
  const int64_t low = c & -c;
  if (c > 0 && is_power_of_two(c + low)) return make_int(multiple_below(x, low) - multiple_below(x, c + low), ty);  // a field in the middle
  return atom(Op::IAnd, ty, {a, b});
}
E binary(const BinaryOperator* I, E a, E b) {
  if (is_unknown(a) || is_unknown(b)) return is_unknown(a) ? a : b;
  const Ty ty = type_of(I->getType());
  const int bits = bits_of(ty);
  switch (I->getOpcode()) {
    case Instruction::FAdd: return make_op(Op::FAdd, ty, {a, b});
    case Instruction::FSub: return make_op(Op::FSub, ty, {a, b});
    case Instruction::FMul: return make_op(Op::FMul, ty, {a, b});
    case Instruction::FDiv: return make_op(Op::FDiv, ty, {a, b});
    case Instruction::FRem: return make_unknown(ty, "floating-point remainder");
    default: break;
  }
  if (ty == Ty::I1) switch (I->getOpcode()) {
      case Instruction::And: case Instruction::Mul: return make_and(a, b);
      case Instruction::Or: return make_or(a, b);
      case Instruction::Xor: case Instruction::Add: case Instruction::Sub: return make_or(make_and(a, make_not(b)), make_and(make_not(a), b));
      default: return make_unknown(ty, "arithmetic on bits");
    }
  Poly x = poly_of(a), y = poly_of(b), r;
  if (x.is_constant() && y.is_constant()) return folded_integers(I->getOpcode(), ty, x.constant_term(), y.constant_term());
  if (I->isShift() && !(as_unsigned(y, bits, r) && prove(constant(bits - 1) - r)) && !guarded_shift(I, unsigned(bits)))
    return make_unknown(ty, "shift count may exceed the width");
  if (I->isCommutative() && x.is_constant()) std::swap(x, y), std::swap(a, b);
  const bool by_constant = y.is_constant();
  const int64_t c = y.constant_term();
  switch (I->getOpcode()) {
    case Instruction::Add: return make_int(x + y, ty);
    case Instruction::Sub: return make_int(x - y, ty);
    case Instruction::Mul: return make_int(x * y, ty);
    case Instruction::Shl:
      if (by_constant && c >= 0 && c < bits) return make_int(x * int64_t(uint64_t(1) << c), ty);
      return atom(Op::IShl, ty, {a, b});
    case Instruction::LShr:
      if (by_constant && c == 0) return a;
      if (by_constant && c > 0 && c < std::min(bits, 62) && as_unsigned(x, bits, r)) return make_int(floor_div(r, int64_t(1) << c), ty);
      return atom(Op::ILShr, ty, {a, b});
    case Instruction::AShr:
      if (by_constant && c == 0) return a;
      if (by_constant && c > 0 && c < std::min(bits, 62) && as_signed(x, bits, r)) return make_int(floor_div(r, int64_t(1) << c), ty);
      return atom(Op::IAShr, ty, {a, b});
    case Instruction::And: return by_constant ? and_constant(a, b, ty, x, c) : atom(Op::IAnd, ty, {a, b});
    case Instruction::Or: {
      if (by_constant && c == 0) return a;
      int64_t above = 1;
      while (above <= c && above < int64_t(1) << 62) above <<= 1;
      const bool disjoint = cast<PossiblyDisjointInst>(I)->isDisjoint();
      if (disjoint || (by_constant && c > 0 && above > c && (x - multiple_below(x, above)).is_zero())) return make_int(x + y, ty);
      return atom(Op::IOr, ty, {a, b});
    }
    case Instruction::Xor: return by_constant && c == -1 ? make_int(-x - constant(1), ty) : atom(Op::IXor, ty, {a, b});
    case Instruction::UDiv: return by_constant && c > 0 && as_unsigned(x, bits, r) ? make_int(floor_div(r, c), ty) : atom(Op::IDivU, ty, {a, b});
    case Instruction::SDiv: return by_constant && c > 0 && as_signed(x, bits, r) && prove(r) ? make_int(floor_div(r, c), ty) : atom(Op::IDivS, ty, {a, b});
    case Instruction::URem:
      if (by_constant && c > 0 && as_unsigned(x, bits, r)) return make_int(r - multiple_below(r, c), ty);
      if (by_constant && is_power_of_two(c)) return make_int(x - multiple_below(x, c), ty);
      return atom(Op::IRemU, ty, {a, b});
    case Instruction::SRem:
      if (by_constant && c > 0 && as_signed(x, bits, r) && prove(r)) return make_int(r - multiple_below(r, c), ty);
      return atom(Op::IRemS, ty, {a, b});
    default: return make_unknown(ty, "integer operation");
  }
}

// ---- conversions and comparisons ------------------------------------------------------------------------------------------------------------------

E convert(const CastInst* I, E a) {
  const Ty to = type_of(I->getType()), from = a->ty;
  if (is_unknown(a)) return make_unknown(to, a->why);
  const int bits = bits_of(from);
  Poly r;
  switch (I->getOpcode()) {
    case Instruction::SExt:
      if (from == Ty::I1) return make_select(a, make_int(constant(-1), to), make_int(Poly(), to));
      return as_signed(poly_of(a), bits, r) ? make_int(r, to) : make_unknown(to, "sign extension of a value that may wrap");
    case Instruction::ZExt:
      if (from == Ty::I1) return make_select(a, make_int(constant(1), to), make_int(Poly(), to));
      return as_unsigned(poly_of(a), bits, r) ? make_int(r, to) : make_unknown(to, "zero extension of a value that may wrap");
    case Instruction::Trunc: {
      const Poly p = poly_of(a);
      if (to == Ty::I1) return make_not(make_eq0(p - multiple_below(p, 2)));
      const E load = sole_atom(p);
      if (load && load->k == Kind::Load && bits_of(load->ty) > bits_of(to)) return as_integer(make_load(load->p, to));  // little endian
      return make_int(p, to);
    }
    case Instruction::PtrToInt: case Instruction::IntToPtr: return to == Ty::I64 && from == Ty::I64 ? a : make_unknown(to, "narrow pointer");
    case Instruction::BitCast:
      if (from == to) return a;
      if (is_float(from) && !is_float(to)) return atom(Op::FloatBits, to, {a});
      if (!is_float(from) && is_float(to)) return make_op(Op::BitsFloat, to, {a});
      return make_unknown(to, "bit cast");
    case Instruction::SIToFP:
      if (from == Ty::I1) return make_select(a, make_float(-1, to), make_float(0, to));
      return as_signed(poly_of(a), bits, r) ? make_int_to_float(r, to) : make_unknown(to, "float of an integer that may wrap");
    case Instruction::UIToFP:
      if (from == Ty::I1) return make_select(a, make_float(1, to), make_float(0, to));
      return as_unsigned(poly_of(a), bits, r) ? make_int_to_float(r, to) : make_unknown(to, "float of an integer that may wrap");
    case Instruction::FPExt: case Instruction::FPTrunc: return make_op(Op::FCast, to, {a});
    case Instruction::FPToSI: return atom(Op::FToS, to, {a});
    case Instruction::FPToUI: return atom(Op::FToU, to, {a});
    default: return make_unknown(to, "conversion");
  }
}

static E compare_bits(int predicate, E a, E b) {
  const E differ = make_or(make_and(a, make_not(b)), make_and(make_not(a), b));
  if (predicate == CmpInst::ICMP_NE) return differ;
  return predicate == CmpInst::ICMP_EQ ? make_not(differ) : make_unknown(Ty::I1, "order of bits");
}
static E compare_equal(const Poly& a, const Poly& b, int bits) {
  Poly x = a, y = b;
  const Bounds r = range(x - y);
  const Int128 period = Int128(1) << bits;
  if (!(r.lo > -period && r.hi < period) && !(as_signed(a, bits, x) && as_signed(b, bits, y))) return make_unknown(Ty::I1, "equality of values that may wrap");
  return make_eq0(x - y);
}
E compare(int predicate, E a, E b) {
  if (is_unknown(a) || is_unknown(b)) return is_unknown(a) ? a : b;
  if (a->ty == Ty::I1) return compare_bits(predicate, a, b);
  const Exact exact;
  const auto checked = [&exact](E e) { exact.check(); return e; };
  const int bits = bits_of(a->ty);
  Poly x = poly_of(a), y = poly_of(b), u, v;
  bool strict = false;  // from here on: x < y or x <= y
  switch (predicate) {
    case CmpInst::ICMP_EQ: return checked(compare_equal(x, y, bits));
    case CmpInst::ICMP_NE: return checked(make_not(compare_equal(x, y, bits)));
    case CmpInst::ICMP_SLT: case CmpInst::ICMP_ULT: strict = true; break;
    case CmpInst::ICMP_SGT: case CmpInst::ICMP_UGT: strict = true; [[fallthrough]];
    case CmpInst::ICMP_SGE: case CmpInst::ICMP_UGE: std::swap(x, y); break;
    default: break;
  }
  const Poly margin = constant(strict);
  if (CmpInst::isSigned(CmpInst::Predicate(predicate))) {
    if (!as_signed(x, bits, u) || !as_signed(y, bits, v)) return make_unknown(Ty::I1, "signed comparison of values that may wrap");
    return checked(make_ge0(v - u - margin));
  }
  // A negative number reads as a huge one: 0 <= x < n is often written as a single unsigned comparison.
  const bool have_x = as_unsigned(x, bits, u), have_y = as_unsigned(y, bits, v);
  const Int128 half = Int128(1) << (bits - 1);
  if (have_x && have_y) return checked(make_ge0(v - u - margin));
  if (have_y && range(v).hi < half && as_signed(x, bits, u)) return checked(make_and(make_ge0(u), make_ge0(v - u - margin)));
  if (have_x && range(u).hi < half && as_signed(y, bits, v)) return checked(make_or(make_not(make_ge0(v)), make_ge0(v - u - margin)));
  return make_unknown(Ty::I1, "unsigned comparison of values that may wrap");
}

// ---- calls ----------------------------------------------------------------------------------------------------------------------------------------

// The number that the low `bits` of p stand for, whatever the range of p. False if that cannot be written down.
static bool signed_value(const Poly& p, int bits, Poly& out) {
  if (as_signed(p, bits, out)) return true;
  if (bits > 32) return false;
  out = signed_representative(p, bits);
  return true;
}
static E integer_extreme(Ty ty, E a, E b, bool is_signed, bool minimum) {
  const int bits = bits_of(ty);
  const Poly p = poly_of(a), q = poly_of(b);
  Poly x, y;
  const Int128 half = Int128(1) << (bits - 1);
  // IMin and IMax compare signed numbers, so unsigned ones have to be below half of the range.
  if (is_signed ? signed_value(p, bits, x) && signed_value(q, bits, y) : as_unsigned(p, bits, x) && as_unsigned(q, bits, y) && range(x).hi < half && range(y).hi < half)
    return atom(minimum ? Op::IMin : Op::IMax, ty, {make_int(x, ty), make_int(y, ty)});
  return is_signed ? make_unknown(ty, "minimum of values that may wrap") : atom(minimum ? Op::UMin : Op::UMax, ty, {a, b});
}
static Op math_function(StringRef name) {
  const ir::IntrInfo f = ir::parse(name);
  if (f.id == ir::Intr::FMin) return Op::FMin;
  if (f.id == ir::Intr::FMax) return Op::FMax;
  if (f.id == ir::Intr::Approx) switch (f.fn) {
      case ir::ApproxFn::Sin: return Op::Sin;
      case ir::ApproxFn::Cos: return Op::Cos;
      case ir::ApproxFn::Rsqrt: return Op::RSqrt;
      case ir::ApproxFn::Sqrt: return Op::ApproxSqrt;
      default: return Op::None;
    }
  if (!name.consume_front("__gw_") && !name.consume_front("__nv_")) return Op::None;
  if (name == "sinf" || name == "sin") return Op::Sin;
  if (name == "cosf" || name == "cos") return Op::Cos;
  if (name == "rsqrtf" || name == "rsqrt") return Op::RSqrt;
  if (name == "expf" || name == "exp") return Op::Exp;
  if (name == "logf" || name == "log") return Op::Log;
  return Op::None;
}
E pure_call(const CallInst* C, const std::vector<E>& a) {
  const Function* f = C->getCalledFunction();
  const Ty ty = type_of(C->getType());
  for (E x : a)
    if (is_unknown(x)) return make_unknown(ty, x->why);
  switch (C->getIntrinsicID()) {
    case Intrinsic::fma: return make_op(Op::Fma, ty, a);
    case Intrinsic::sqrt: return make_op(Op::Sqrt, ty, a);
    case Intrinsic::fabs: return make_op(Op::FAbs, ty, a);
    case Intrinsic::smin: return integer_extreme(ty, a[0], a[1], true, true);
    case Intrinsic::smax: return integer_extreme(ty, a[0], a[1], true, false);
    case Intrinsic::umin: return integer_extreme(ty, a[0], a[1], false, true);
    case Intrinsic::umax: return integer_extreme(ty, a[0], a[1], false, false);
    case Intrinsic::abs: {
      Poly x;
      if (!as_signed(poly_of(a[0]), bits_of(ty), x)) return make_unknown(ty, "absolute value of an integer that may wrap");
      return atom(Op::IMax, ty, {make_int(x, ty), make_int(-x, ty)});
    }
    default: break;
  }
  if (const Op op = math_function(f->getName()); op != Op::None) return make_op(op, ty, a);
  return C->doesNotAccessMemory() ? make_unknown(ty, "result of a function that is not modelled") : nullptr;
}

}  // namespace gw::lift
