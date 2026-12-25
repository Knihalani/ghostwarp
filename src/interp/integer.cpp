// Which function of integer.h an integer instruction stands for.
#include "interp/integer.h"

#include "interp/machine.h"

namespace gw::interp {
namespace {

using namespace integer;
using ptx::Inst;
using ptx::Mod;
using ptx::Op;
using ptx::Type;

// Calls f with a value of the C++ type of t, or returns null. .b types are unsigned.
template <class F> Handler with_type(Type t, F&& f) {
  switch (t) {
    case Type::B8: case Type::U8: return f(uint8_t());
    case Type::S8: return f(int8_t());
    case Type::B16: case Type::U16: return f(uint16_t());
    case Type::S16: return f(int16_t());
    case Type::B32: case Type::U32: return f(uint32_t());
    case Type::S32: return f(int32_t());
    case Type::B64: case Type::U64: return f(uint64_t());
    case Type::S64: return f(int64_t());
    default: return nullptr;
  }
}
template <class F> Handler with_wide_type(Type t, F&& f) {  // 16 and 32 bits: f(T(), double width())
  switch (t) {
    case Type::U16: return f(uint16_t(), uint32_t());
    case Type::S16: return f(int16_t(), int32_t());
    case Type::U32: return f(uint32_t(), uint64_t());
    case Type::S32: return f(int32_t(), int64_t());
    default: return nullptr;
  }
}

// ---- carry ----

// add.cc, addc, sub.cc, subc, mad.cc, madc. For subtraction the carry flag is a borrow.
template <class T, bool Subtract, bool UseCarry> void with_carry(Thread& t, const Step& s) {
  const unsigned __int128 a = t.get<T>(s.src[0]), b = t.get<T>(s.src[1]), c = UseCarry && t.carry;
  const unsigned __int128 r = Subtract ? a - b - c : a + b + c;
  if (s.flags) t.carry = r >> kBits<T> & 1;
  t.set<T>(s.dest, T(r));
}
template <class T, bool High, bool UseCarry> void multiply_with_carry(Thread& t, const Step& s) {
  using V = std::make_unsigned_t<T>;
  const T a = t.get<T>(s.src[0]), b = t.get<T>(s.src[1]);
  const unsigned __int128 product = V(High ? mul_hi(a, b) : mul_lo(a, b));
  const unsigned __int128 r = product + t.get<V>(s.src[2]) + (UseCarry && t.carry);
  if (s.flags) t.carry = r >> kBits<T> & 1;
  t.set<V>(s.dest, V(r));
}

Handler carry_handler(const Inst& inst, Step* s) {
  s->flags = inst.has(Mod::Cc);
  const bool high = inst.has(Mod::Hi);
  return with_type(inst.type, [&](auto v) -> Handler {
    using T = decltype(v);
    if constexpr (sizeof(T) < 4) return nullptr;
    else {
      using V = U<T>;
      switch (inst.op) {
        case Op::Add: return &with_carry<V, false, false>;
        case Op::Addc: return &with_carry<V, false, true>;
        case Op::Sub: return &with_carry<V, true, false>;
        case Op::Subc: return &with_carry<V, true, true>;
        case Op::Mad: return high ? &multiply_with_carry<T, true, false> : &multiply_with_carry<T, false, false>;
        default: return high ? &multiply_with_carry<T, true, true> : &multiply_with_carry<T, false, true>;
      }
    }
  });
}

// ---- products ----

Handler product_handler(const Inst& inst) {
  const bool adds = inst.op == Op::Mad;
  const bool high = inst.has(Mod::Hi);
  if (inst.has(Mod::Sat)) return high && adds && inst.type == Type::S32 ? pure<&mad_hi_sat> : nullptr;
  if (inst.has(Mod::Wide)) {
    return with_wide_type(inst.type, [&]<class T, class W>(T, W) -> Handler { return adds ? pure<&mad_wide<W, T>> : pure<&mul_wide<W, T>>; });
  }
  if (!high && !inst.has(Mod::Lo)) return nullptr;
  return with_type(inst.type, [&]<class T>(T) -> Handler {
    if (adds) return high ? pure<&mad_hi<T>> : pure<&mad_lo<T>>;
    return high ? pure<&mul_hi<T>> : pure<&mul_lo<T>>;
  });
}

Handler product24_handler(const Inst& inst) {
  const bool high = inst.has(Mod::Hi);
  if (inst.has(Mod::Sat)) return high && inst.type == Type::S32 ? pure<&mad24_hi_sat> : nullptr;
  return with_type(inst.type, [&]<class T>(T) -> Handler {
    if constexpr (sizeof(T) != 4) return nullptr;
    else if (inst.op == Op::Mad24) return high ? pure<&mad24_hi<T>> : pure<&mad24_lo<T>>;
    else return high ? pure<&mul24_hi<T>> : pure<&mul24_lo<T>>;
  });
}

// ---- minimum, maximum ----

template <class T, bool Min, bool Relu> constexpr auto kMinMax = Min ? (Relu ? &min_relu<T> : &min<T>) : (Relu ? &max_relu<T> : &max<T>);
template <class T, bool Min, bool Relu> void min_max(Thread& t, const Step& s) {
  const auto f = kMinMax<T, Min, Relu>;
  T r = f(t.get<T>(s.src[0]), t.get<T>(s.src[1]));
  if (s.count == 3) r = f(r, t.get<T>(s.src[2]));
  t.set<T>(s.dest, r);
}
template <class T, bool Min> uint32_t min_max_halves(uint32_t a, uint32_t b) {
  return on_halves<T, Min ? &min<T> : &max<T>>(a, b);
}
template <class T, bool Min> uint32_t min_max_halves_relu(uint32_t a, uint32_t b) {
  return on_halves<T, Min ? &min_relu<T> : &max_relu<T>>(a, b);
}

Handler min_max_handler(const Inst& inst) {
  const bool relu = inst.has(Mod::Relu), is_min = inst.op == Op::Min;
  if (relu && !ptx::is_signed(inst.type)) return nullptr;
  if (ptx::is_packed(inst.type)) {
    if (inst.ops.size() != 3) return nullptr;
    if (inst.type == Type::U16x2) return is_min ? pure<&min_max_halves<uint16_t, true>> : pure<&min_max_halves<uint16_t, false>>;
    if (relu) return is_min ? pure<&min_max_halves_relu<int16_t, true>> : pure<&min_max_halves_relu<int16_t, false>>;
    return is_min ? pure<&min_max_halves<int16_t, true>> : pure<&min_max_halves<int16_t, false>>;
  }
  return with_type(inst.type, [&]<class T>(T) -> Handler {
    if (relu) return is_min ? &min_max<T, true, true> : &min_max<T, false, true>;
    return is_min ? &min_max<T, true, false> : &min_max<T, false, false>;
  });
}

// ---- comparisons ----

template <class T> bool holds(ptx::Compare c, T a, T b) {
  switch (c) {
    case ptx::Compare::Eq: return a == b;
    case ptx::Compare::Ne: return a != b;
    case ptx::Compare::Lt: return a < b;
    case ptx::Compare::Le: return a <= b;
    case ptx::Compare::Gt: return a > b;
    default: return a >= b;
  }
}
template <class T> void compare(Thread& t, const Step& s) {
  store_comparison(t, s, holds<T>(ptx::Compare(s.mode), t.get<T>(s.src[0]), t.get<T>(s.src[1])));
}

Handler dot_handler(const Inst& inst) {
  const bool a = inst.type == Type::S32, b = inst.type2 == Type::S32, high = inst.has(Mod::Hi);
  if (inst.op == Op::Dp4a) {
    return a ? (b ? pure<&dp4a<int8_t, int8_t>> : pure<&dp4a<int8_t, uint8_t>>) : (b ? pure<&dp4a<uint8_t, int8_t>> : pure<&dp4a<uint8_t, uint8_t>>);
  }
  if (high) {
    return a ? (b ? pure<&dp2a<int16_t, int8_t, 2>> : pure<&dp2a<int16_t, uint8_t, 2>>)
             : (b ? pure<&dp2a<uint16_t, int8_t, 2>> : pure<&dp2a<uint16_t, uint8_t, 2>>);
  }
  return a ? (b ? pure<&dp2a<int16_t, int8_t, 0>> : pure<&dp2a<int16_t, uint8_t, 0>>)
           : (b ? pure<&dp2a<uint16_t, int8_t, 0>> : pure<&dp2a<uint16_t, uint8_t, 0>>);
}

Handler prmt_handler(const Inst& inst) {
  static constexpr Mod kModes[] = {Mod::F4e, Mod::B4e, Mod::Rc8, Mod::Ecl, Mod::Ecr, Mod::Rc16};
  switch (inst.mods.first_of(kModes)) {
    case Mod::F4e: return pure<&prmt_mode<PrmtMode::F4e>>;
    case Mod::B4e: return pure<&prmt_mode<PrmtMode::B4e>>;
    case Mod::Rc8: return pure<&prmt_mode<PrmtMode::Rc8>>;
    case Mod::Ecl: return pure<&prmt_mode<PrmtMode::Ecl>>;
    case Mod::Ecr: return pure<&prmt_mode<PrmtMode::Ecr>>;
    case Mod::Rc16: return pure<&prmt_mode<PrmtMode::Rc16>>;
    default: return pure<&prmt>;
  }
}

Handler shf_handler(const Inst& inst) {
  const bool clamp = inst.has(Mod::Clamp);
  if (clamp == inst.has(Mod::Wrap)) return nullptr;
  if (inst.has(Mod::Left)) return clamp ? pure<&shf<true, true>> : pure<&shf<true, false>>;
  return clamp ? pure<&shf<false, true>> : pure<&shf<false, false>>;
}

// lop3.boolop: d|p = lut(a, b, c), p = (d != 0) boolop q.
void lookup_table(Thread& t, const Step& s) {
  const uint32_t d = lop3(t.get<uint32_t>(s.src[0]), t.get<uint32_t>(s.src[1]), t.get<uint32_t>(s.src[2]), t.get<uint32_t>(s.src[3]));
  t.set<uint32_t>(s.dest, d);
  if (s.count != 5) return;
  const bool q = t.get<bool>(s.src[4]);
  t.set<bool>(s.dest2, s.mode ? d != 0 || q : d != 0 && q);
}

// Conversion between integers, saturating: to the range of the destination.
template <class To, class From> To saturate_to(From v) {
  constexpr __int128 low = std::numeric_limits<To>::min(), high = std::numeric_limits<To>::max();
  return To(std::clamp<__int128>(v, low, high));
}

Handler conversion_handler(const Inst& inst) {
  return with_type(inst.type, [&]<class To>(To) {
    return with_type(inst.type2, [&]<class From>(From) -> Handler {
      return inst.has(Mod::Sat) ? pure<&saturate_to<To, From>> : pure<&resize<To, From>>;
    });
  });
}

Handler predicate_handler(const Inst& inst) {
  switch (inst.op) {
    case Op::And: return pure<&bit_and<bool>>;
    case Op::Or: return pure<&bit_or<bool>>;
    case Op::Xor: return pure<&bit_xor<bool>>;
    case Op::Not: return pure<&logical_not>;
    default: return nullptr;
  }
}

Handler halves_handler(const Inst& inst) {
  if (inst.has(Mod::Sat) || inst.has(Mod::Cc)) return nullptr;
  if (inst.op == Op::Add) return pure<&on_halves<uint16_t, &add<uint16_t>>>;
  if (inst.op == Op::Sub) return pure<&on_halves<uint16_t, &sub<uint16_t>>>;
  return nullptr;
}

// Everything else: one function template per opcode.
template <class T> Handler typed_handler(const Inst& inst) {
  constexpr bool is_word = sizeof(T) >= 4;
  switch (inst.op) {
    case Op::Add: return pure<&add<T>>;
    case Op::Sub: return pure<&sub<T>>;
    case Op::Sad: return pure<&sad<T>>;
    case Op::Div: return pure<&div<T>>;
    case Op::Rem: return pure<&rem<T>>;
    case Op::Abs: return pure<&integer::abs<T>>;
    case Op::Neg: return pure<&neg<T>>;
    case Op::And: return pure<&bit_and<T>>;
    case Op::Or: return pure<&bit_or<T>>;
    case Op::Xor: return pure<&bit_xor<T>>;
    case Op::Not: return pure<&bit_not<T>>;
    case Op::Cnot: return pure<&cnot<T>>;
    case Op::Shl: return pure<&shl<T>>;
    case Op::Shr: return pure<&shr<T>>;
    case Op::Selp: return pure<&integer::select<T>>;
    case Op::Slct: return pure<&select_sign<T>>;
    case Op::Set: case Op::Setp: return &compare<T>;
    default: break;
  }
  if constexpr (is_word) {
    switch (inst.op) {
      case Op::Bfind: return inst.has(Mod::Shiftamt) ? pure<&bfind_shift<T>> : pure<&bfind<T>>;
      case Op::Bfe: return pure<&bfe<T>>;
      default: break;
    }
  }
  if constexpr (is_word && std::is_unsigned_v<T>) {
    switch (inst.op) {
      case Op::Popc: return pure<&popc<T>>;
      case Op::Clz: return pure<&clz<T>>;
      case Op::Brev: return pure<&brev<T>>;
      case Op::Bfi: return pure<&bfi<T>>;
      default: break;
    }
  }
  if constexpr (sizeof(T) == 4) {
    if (inst.op == Op::Szext && inst.has(Mod::Clamp) != inst.has(Mod::Wrap)) return inst.has(Mod::Clamp) ? pure<&szext<T, true>> : pure<&szext<T, false>>;
  }
  return nullptr;
}

}  // namespace

void store_comparison(Thread& t, const Step& s, bool r) {
  bool other = !r;                   // `p|q`: q is the complement, combined with the third operand like p
  if (s.count == 3) {
    const bool c = t.get<bool>(s.src[2]);
    switch (ptx::Combine(s.flags >> kCombineShift)) {
      case ptx::Combine::And: r = r && c, other = other && c; break;
      case ptx::Combine::Or: r = r || c, other = other || c; break;
      default: r = r != c, other = other != c; break;
    }
  }
  if (s.inst->op == Op::Setp) {
    t.set<bool>(s.dest, r);
    t.set<bool>(s.dest2, other);
  } else if (s.inst->type == Type::F32) {
    t.set<uint32_t>(s.dest, r ? 0x3f800000 : 0);
  } else if (s.inst->type == Type::F16) {
    t.set<uint16_t>(s.dest, r ? 0x3c00 : 0);
  } else {
    t.set<uint32_t>(s.dest, r ? ~0u : 0);
  }
}

Handler integer_handler(const Inst& inst, Step* s) {
  switch (inst.op) {
    case Op::Addc: case Op::Subc: case Op::Madc: return carry_handler(inst, s);
    case Op::Add: case Op::Sub: case Op::Mad:
      if (inst.has(Mod::Cc)) return carry_handler(inst, s);
      if (inst.op == Op::Mad) return product_handler(inst);
      if (inst.has(Mod::Sat)) return inst.type != Type::S32 ? nullptr : inst.op == Op::Add ? pure<&add_sat> : pure<&sub_sat>;
      break;
    case Op::Mul: return product_handler(inst);
    case Op::Mul24: case Op::Mad24: return product24_handler(inst);
    case Op::Min: case Op::Max: return min_max_handler(inst);
    case Op::Fns: return pure<&fns>;
    case Op::Bmsk: return inst.has(Mod::Clamp) ? pure<&bmsk<true>> : pure<&bmsk<false>>;
    case Op::Dp4a: case Op::Dp2a: return dot_handler(inst);
    case Op::Clmad: return inst.has(Mod::Hi) ? pure<&clmad<true>> : pure<&clmad<false>>;
    case Op::Prmt: return prmt_handler(inst);
    case Op::Shf: return shf_handler(inst);
    case Op::Lop3: s->mode = inst.has(Mod::Or); return &lookup_table;
    case Op::Cvt: return conversion_handler(inst);
    case Op::Set: case Op::Setp: {
      const ptx::Compare c = inst.compare();
      if (c > ptx::Compare::Ge) return nullptr;
      s->mode = uint8_t(c), s->flags = uint8_t(uint8_t(inst.combine()) << kCombineShift);
      return with_type(inst.op == Op::Set ? inst.type2 : inst.type, [&]<class T>(T) { return typed_handler<T>(inst); });
    }
    default: break;
  }
  if (inst.type == Type::Pred) return predicate_handler(inst);
  if (ptx::is_packed(inst.type)) return halves_handler(inst);
  const bool chooses = inst.op == Op::Selp || inst.op == Op::Slct;  // between numbers of any kind
  return with_type(chooses ? ptx::bit_type(ptx::bits(inst.type)) : inst.type, [&]<class T>(T) { return typed_handler<T>(inst); });
}

}  // namespace gw::interp
