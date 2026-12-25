// Floating-point instructions and conversions.
#include <limits>

#include "interp/integer.h"
#include "interp/machine.h"
#include "interp/number.h"

namespace gw::interp {
namespace {

using ptx::Inst;
using ptx::Mod;
using ptx::Op;
using ptx::Type;

bool is_directed(Rounding r) { return r == Rounding::Zero || r == Rounding::Down || r == Rounding::Up; }

// ---- arithmetic on one number ----
//
// f16 and bf16 operands are computed on as float. For add, mul, div and sqrt that rounds twice, which is harmless when the wide format has more than twice
// the bits; fma is not such a case and gets its own path.

template <class W> W clamp_unit(W v) { return v > 0 ? (v < 1 ? v : W(1)) : W(0); }

// PTX minimum: a NaN loses, -0 is below +0.
template <class W> W minimum(W a, W b) {
  if (a != a) return b != b ? std::numeric_limits<W>::quiet_NaN() : b;
  if (b != b) return a;
  if (a == b) return std::signbit(a) ? a : b;
  return a < b ? a : b;
}
template <class W> W maximum(W a, W b) { return -minimum(W(-a), W(-b)); }

template <class W> W min_max(const Step& s, bool is_min, const W* v) {
  W r = s.flags & kAbs ? std::fabs(v[0]) : v[0];
  for (int i = 1; i < s.count; i++) {
    const W b = s.flags & kAbs ? std::fabs(v[i]) : v[i];
    if (s.flags & kNaN && (r != r || b != b)) r = std::numeric_limits<W>::quiet_NaN();
    else r = is_min ? minimum(r, b) : maximum(r, b);
  }
  if (s.flags & kXorSign && r == r) r = std::copysign(r, std::signbit(v[0]) != std::signbit(v[1]) ? W(-1) : W(1));
  return r;
}

template <class W> W approximate(Thread& t, const Step& s, W v) {
  if (!s.math) fail(t, s, GW_ERROR_NOT_SUPPORTED, "the approximation is not available");
  if (s.math->ty == Ty::F64) {
    const double in = double(v);
    double out[2];
    mathlib::eval(*s.math, &in, out);
    return W(out[0]);
  }
  const float in = float(v);
  float out[2];
  mathlib::eval(*s.math, &in, out);
  return W(out[0]);
}

template <class W> W basic(Op op, const W* v) {
  switch (op) {
    case Op::Add: return v[0] + v[1];
    case Op::Sub: return v[0] - v[1];
    case Op::Mul: return v[0] * v[1];
    case Op::Div: return v[0] / v[1];
    case Op::Mad: case Op::Fma: return std::fma(v[0], v[1], v[2]);
    case Op::Rcp: return W(1) / v[0];
    case Op::Sqrt: return std::sqrt(v[0]);
    case Op::Abs: return std::fabs(v[0]);
    case Op::Neg: return -v[0];
    case Op::Copysign: return std::copysign(v[1], v[0]);
    default: return 0;               // the selection below lets nothing else through
  }
}

template <class W> W with_rounding(Op op, Rounding mode, const W* v) {
  const RoundingScope scope(mode);
  const W in[3] = {opaque(v[0]), opaque(v[1]), opaque(v[2])};
  return opaque(basic(op, in));
}

// T is the format of the result, S that of the first operands (narrower in mixed-precision instructions, whose last operand is of format T).
template <class T, class S> T compute(Thread& t, const Step& s, const S* narrow, T last) {
  using W = decltype(widen(T()));
  const Op op = s.inst->op;
  const bool flushes = s.flags & kFlush;
  W v[3] = {};
  for (int i = 0; i < s.count; i++) {
    const bool is_last = i == s.count - 1;
    W x = is_last ? W(widen(last)) : W(widen(narrow[i]));
    if (flushes && (is_last || std::is_same_v<T, S>)) x = flush(x);
    v[i] = x;
  }
  if constexpr (sizeof(T) == 2) {
    if (op == Op::Fma) {             // both products are exact in double
      const T r = round_to<T>(add_to_odd(double(v[0]) * double(v[1]), v[2]), Rounding::Nearest);
      return s.flags & kSaturate ? round_to<T>(clamp_unit(widen(r)), Rounding::Nearest)
             : s.flags & kRelu && widen(r) < 0 ? T{0} : r;
    }
  }
  W r;
  const Rounding mode = Rounding(s.mode);
  const bool is_estimate = s.math || op == Op::Rsqrt || (s.inst->has(Mod::Approx) && op != Op::Div);  // div.approx is an exact division, as in the lowered form
  if (op == Op::Min || op == Op::Max) r = min_max(s, op == Op::Min, v);
  else if (is_estimate) r = approximate(t, s, v[0]);
  else r = is_directed(mode) ? with_rounding(op, mode, v) : basic(op, v);
  if (flushes) r = flush(r);
  if (s.flags & kSaturate) r = clamp_unit(r);
  if (s.flags & kRelu && r < 0) r = 0;
  if constexpr (sizeof(T) == 2) return round_to<T>(double(r), Rounding::Nearest);
  else return r;
}

template <class T, class S> void arithmetic(Thread& t, const Step& s) {
  S narrow[3];
  for (int i = 0; i + 1 < s.count; i++) narrow[i] = t.get<S>(s.src[i]);
  t.set<T>(s.dest, compute<T, S>(t, s, narrow, t.get<T>(s.src[s.count - 1])));
}

// f16x2 and friends: element by element.
template <class T, int N> struct Packed { T v[N]; };
template <class T, int N> void packed_arithmetic(Thread& t, const Step& s) {
  Packed<T, N> in[3], out;
  for (int i = 0; i < s.count; i++) in[i] = t.get<Packed<T, N>>(s.src[i]);
  for (int e = 0; e < N; e++) {
    T narrow[3];
    for (int i = 0; i + 1 < s.count; i++) narrow[i] = in[i].v[e];
    out.v[e] = compute<T, T>(t, s, narrow, in[s.count - 1].v[e]);
  }
  t.set(s.dest, out);
}

// abs and neg of bf16 and f16 keep the bits of a NaN; so do the conversions above, up to its payload, which nobody may rely on.

// rcp.approx.ftz.f64 and rsqrt.approx.ftz.f64 only see and produce the upper 32 bits.
template <bool SquareRoot> double high_word_reciprocal(double v) {
  const auto cut = [](double x) { return std::bit_cast<double>(bits_of(flush(x)) & 0xffffffff00000000ull); };
  double x = cut(v);
  if (SquareRoot) x = std::sqrt(x);
  const double r = cut(1.0 / x);
  return r != r ? std::bit_cast<double>(0x7fffffff00000000ull) : r;
}

template <class T> void class_test(Thread& t, const Step& s) {
  const T v = t.get<T>(s.src[0]);
  const int c = std::fpclassify(v);
  // FP_SUBNORMAL is decided on the bits, whatever MXCSR says.
  const bool subnormal = bits_of(flush(v)) != bits_of(v);
  bool r;
  switch (Mod(s.mode)) {
    case Mod::Finite: r = std::isfinite(v); break;
    case Mod::Infinite: r = std::isinf(v); break;
    case Mod::Number: r = v == v; break;
    case Mod::Notanumber: r = v != v; break;
    case Mod::Normal: r = c == FP_NORMAL && !subnormal; break;
    default: r = subnormal; break;
  }
  t.set<bool>(s.dest, r);
}

Handler arithmetic_handler(const Inst& inst, Step* s) {
  const Rounding mode = inst.rounding();
  if (mode == Rounding::NearestAway) return nullptr;
  s->mode = uint8_t(mode);
  s->flags = uint8_t((inst.has(Mod::Ftz) ? kFlush : 0) | (inst.has(Mod::Sat) ? kSaturate : 0) | (inst.has(Mod::Relu) ? kRelu : 0) |
                     (inst.has(Mod::NaN) ? kNaN : 0) | (inst.has(Mod::Abs) ? kAbs : 0) | (inst.has(Mod::Xorsign) ? kXorSign : 0));
  const Type element = ptx::element(inst.type);
  if (is_directed(mode) && element != Type::F32 && element != Type::F64) return nullptr;
  if (inst.has(Mod::Xorsign) && (!inst.has(Mod::Abs) || inst.ops.size() != 3)) return nullptr;

  const char* function = nullptr;
  switch (inst.op) {
    case Op::Add: case Op::Sub: case Op::Mul: case Op::Mad: case Op::Fma: case Op::Div: case Op::Min: case Op::Max: case Op::Abs: case Op::Neg:
    case Op::Copysign: break;
    case Op::Rcp: if (inst.has(Mod::Approx)) function = "rcp"; break;
    case Op::Sqrt: if (inst.has(Mod::Approx)) function = "sqrt"; break;
    case Op::Rsqrt: function = "rsqrt"; break;
    case Op::Sin: function = "sin"; break;
    case Op::Cos: function = "cos"; break;
    case Op::Lg2: function = "lg2"; break;
    case Op::Ex2: function = "ex2"; break;
    case Op::Tanh: function = "tanh"; break;
    default: return nullptr;
  }
  if (inst.type == Type::F64 && inst.has(Mod::Ftz)) {
    if (inst.op == Op::Rcp && inst.has(Mod::Approx)) return pure<&high_word_reciprocal<false>>;
    if (inst.op == Op::Rsqrt) return pure<&high_word_reciprocal<true>>;
    return nullptr;
  }
  if (function) {
    if (inst.op == Op::Rcp && inst.type == Type::F64) return nullptr;
    s->math = mathlib::lookup(std::string("gw.approx.") + function + (element == Type::F64 ? ".f64" : ".f32"));
  }
  switch (inst.type) {
    case Type::F16: return &arithmetic<Half, Half>;
    case Type::BF16: return &arithmetic<Bfloat, Bfloat>;
    case Type::F32:
      return inst.type2 == Type::F16 ? &arithmetic<float, Half> : inst.type2 == Type::BF16 ? &arithmetic<float, Bfloat> : &arithmetic<float, float>;
    case Type::F64: return &arithmetic<double, double>;
    case Type::F16x2: return &packed_arithmetic<Half, 2>;
    case Type::BF16x2: return &packed_arithmetic<Bfloat, 2>;
    case Type::F32x2: return &packed_arithmetic<float, 2>;
    default: return nullptr;
  }
}

// ---- comparisons ----

template <class W> bool holds(ptx::Compare c, W a, W b) {
  using ptx::Compare;
  const bool unordered = a != a || b != b;
  switch (c) {
    case Compare::Eq: return a == b;
    case Compare::Ne: return !unordered && a != b;
    case Compare::Lt: return a < b;
    case Compare::Le: return a <= b;
    case Compare::Gt: return a > b;
    case Compare::Ge: return a >= b;
    case Compare::Equ: return unordered || a == b;
    case Compare::Neu: return a != b;
    case Compare::Ltu: return !(a >= b);
    case Compare::Leu: return !(a > b);
    case Compare::Gtu: return !(a <= b);
    case Compare::Geu: return !(a < b);
    case Compare::Num: return !unordered;
    case Compare::Nan: return unordered;
  }
  return false;
}
template <class T> bool holds_for(const Step& s, T a, T b) {
  auto x = widen(a), y = widen(b);
  if (s.flags & kFlush) x = flush(x), y = flush(y);
  return holds(ptx::Compare(s.mode), x, y);
}
template <class T> void compare(Thread& t, const Step& s) { store_comparison(t, s, holds_for(s, t.get<T>(s.src[0]), t.get<T>(s.src[1]))); }

// setp.f16x2: p gets the result of the lower elements, q that of the upper ones.
template <class T> void compare_packed(Thread& t, const Step& s) {
  const auto a = t.get<Packed<T, 2>>(s.src[0]), b = t.get<Packed<T, 2>>(s.src[1]);
  for (int e = 0; e < 2; e++) {
    bool r = holds_for(s, a.v[e], b.v[e]);
    if (s.count == 3) {
      const bool c = t.get<bool>(s.src[2]);
      const auto combine = ptx::Combine(s.flags >> kCombineShift);
      r = combine == ptx::Combine::And ? r && c : combine == ptx::Combine::Or ? r || c : r != c;
    }
    t.set<bool>(e ? s.dest2 : s.dest, r);
  }
}

Handler comparison_handler(const Inst& inst, Step* s) {
  s->mode = uint8_t(inst.compare());
  s->flags = uint8_t(uint8_t(inst.combine()) << kCombineShift | (inst.has(Mod::Ftz) ? kFlush : 0));
  switch (inst.op == Op::Set ? inst.type2 : inst.type) {
    case Type::F16: return &compare<Half>;
    case Type::BF16: return &compare<Bfloat>;
    case Type::F32: return &compare<float>;
    case Type::F64: return &compare<double>;
    case Type::F16x2: return &compare_packed<Half>;
    case Type::BF16x2: return &compare_packed<Bfloat>;
    default: return integer_handler(inst, s);  // set.f32.s32
  }
}

// slct with an f32 selector: a if c >= 0, -0 counting as 0; a NaN selects b.
template <class T> void select_sign(Thread& t, const Step& s) {
  float c = t.get<float>(s.src[2]);
  if (s.flags & kFlush) c = flush(c);
  t.set<T>(s.dest, c >= 0 ? t.get<T>(s.src[0]) : t.get<T>(s.src[1]));
}
Handler select_handler(const Inst& inst, Step* s) {
  s->flags = inst.has(Mod::Ftz) ? kFlush : 0;
  switch (ptx::bits(inst.type)) {
    case 16: return &select_sign<uint16_t>;
    case 32: return &select_sign<uint32_t>;
    case 64: return &select_sign<uint64_t>;
    default: return nullptr;
  }
}

// ---- cvt ----

// The value of a source as an exact double; only f32 may be flushed.
double read_float(const Thread& t, uint32_t slot, Type from, bool flushes) {
  switch (from) {
    case Type::F16: return widen(t.get<Half>(slot));
    case Type::BF16: return widen(t.get<Bfloat>(slot));
    case Type::F32: {
      const float v = t.get<float>(slot);
      return flushes ? flush(v) : v;
    }
    default: return t.get<double>(slot);
  }
}

__int128 read_integer(const Thread& t, uint32_t slot, Type from) {
  switch (from) {
    case Type::U8: case Type::B8: return t.get<uint8_t>(slot);
    case Type::S8: return t.get<int8_t>(slot);
    case Type::U16: case Type::B16: return t.get<uint16_t>(slot);
    case Type::S16: return t.get<int16_t>(slot);
    case Type::U32: case Type::B32: return t.get<uint32_t>(slot);
    case Type::S32: return t.get<int32_t>(slot);
    case Type::S64: return t.get<int64_t>(slot);
    default: return t.get<uint64_t>(slot);
  }
}

double round_to_integral(Rounding mode, double v) {
  switch (mode) {
    case Rounding::Down: return std::floor(v);
    case Rounding::Up: return std::ceil(v);
    case Rounding::Nearest: {
      const double down = std::floor(v), rest = v - down;  // exact
      const double r = rest > 0.5 || (rest == 0.5 && std::fmod(down, 2) != 0) ? down + 1 : down;
      return std::copysign(r, v);
    }
    default: return std::trunc(v);
  }
}

// Out of range becomes the nearest value in range. NaN gives 0, but 1 << (bits - 1) if 64-bit numbers are involved.
void float_to_int(Thread& t, const Step& s) {
  const Type to = s.inst->type, from = s.inst->type2;
  const unsigned bits = ptx::bits(to);
  const bool sign = ptx::is_signed(to);
  const double v = read_float(t, s.src[0], from, s.flags & kFlush);
  uint64_t r;
  if (v != v) {
    r = from == Type::F64 || bits == 64 ? 1ull << (bits - 1) : 0;
  } else {
    const double whole = round_to_integral(s.inst->integer_rounding(), v);
    const double end = std::ldexp(1.0, int(sign ? bits - 1 : bits));  // first value above the range
    const double low = sign ? -end : 0.0;
    if (whole >= end) r = sign ? (1ull << (bits - 1)) - 1 : ~0ull >> (64 - bits);
    else if (whole <= low) r = sign ? ~0ull << (bits - 1) : 0;
    else r = sign ? uint64_t(int64_t(whole)) : uint64_t(whole);
  }
  if (sign) r = uint64_t(int64_t(r << (64 - bits)) >> (64 - bits));
  else r &= ~0ull >> (64 - bits);
  t.set<uint64_t>(s.dest, r);
}

// An integer as a double that rounds like the integer in formats of up to 24 bits: the bits that do not fit are collected in the last one.
double to_odd(__int128 v) {
  const bool negative = v < 0;
  uint64_t magnitude = negative ? uint64_t(-v) : uint64_t(v);
  if (magnitude >> 53) magnitude = (magnitude & ~0xfffull) | ((magnitude & 0xfff) != 0) << 12;
  const double r = double(magnitude);
  return negative ? -r : r;
}

template <class T> T finish(const Step& s, T v) {
  const Inst& inst = *s.inst;
  using W = decltype(widen(T()));
  W w = widen(v);
  if (s.flags & kFlush && std::is_same_v<T, float>) w = flush(w);
  const W largest = widen(std::bit_cast<T>(typename Format<T>::Bits((typename Format<T>::Bits(kExponentMask<T>) << Format<T>::kMantissa) - 1)));
  if (inst.has(Mod::Satfinite) && std::fabs(w) > largest) w = std::copysign(largest, w);
  if (inst.has(Mod::Relu) && w < 0) w = 0;
  if (inst.has(Mod::Pzo) && w == 0) w = 0;
  if (inst.has(Mod::Sat)) w = clamp_unit(w);
  if constexpr (sizeof(T) == 2) return round_to<T>(w, Rounding::Nearest);
  else return w;
}

template <class T> T float_to_float(const Thread& t, const Step& s, uint32_t slot) {
  const Type from = s.inst->type2;
  const Rounding mode = s.inst->rounding(), integral = s.inst->integer_rounding();
  double v = read_float(t, slot, from, s.flags & kFlush);
  if (integral != Rounding::None) v = round_to_integral(integral, v);
  return finish<T>(s, round_to<T>(v, mode));
}

template <class T> void convert_float(Thread& t, const Step& s) { t.set<T>(s.dest, float_to_float<T>(t, s, s.src[0])); }

// cvt.rn.f16x2.f32 d, a, b: a becomes the upper half.
template <class T> void convert_two(Thread& t, const Step& s) {
  const Packed<T, 2> r{{float_to_float<T>(t, s, s.src[1]), float_to_float<T>(t, s, s.src[0])}};
  t.set(s.dest, r);
}

template <class T> void int_to_float(Thread& t, const Step& s) {
  const __int128 v = read_integer(t, s.src[0], s.inst->type2);
  const Rounding mode = s.inst->rounding();
  T r;
  if constexpr (std::is_same_v<T, double>) {
    // Hardware rounds the conversion of a signed 64-bit integer in the current mode; larger ones are halved, their last bit made sticky.
    const RoundingScope scope(mode);
    if (v <= INT64_MAX) {
      r = opaque(_mm_cvtsd_f64(_mm_cvtsi64_sd(_mm_setzero_pd(), int64_t(v))));
    } else {
      const uint64_t half = uint64_t(v) >> 1 | (uint64_t(v) & 1);
      r = opaque(_mm_cvtsd_f64(_mm_cvtsi64_sd(_mm_setzero_pd(), int64_t(half)))) * 2;
    }
  } else {
    r = round_to<T>(to_odd(v), mode);
  }
  t.set<T>(s.dest, finish<T>(s, r));
}

Handler conversion_handler(const Inst& inst, Step* s) {
  const Type to = inst.type, from = inst.type2;
  const Rounding integral = inst.integer_rounding();
  if (inst.rounding() == Rounding::NearestAway) return nullptr;
  if (inst.has(Mod::Ftz)) s->flags = kFlush;
  if (ptx::is_packed(to)) {
    if (inst.ops.size() != 3 || from != Type::F32) return nullptr;
    return to == Type::F16x2 ? &convert_two<Half> : to == Type::BF16x2 ? &convert_two<Bfloat> : nullptr;
  }
  if (inst.ops.size() != 2 || ptx::is_packed(from)) return nullptr;
  if (!ptx::is_float(to)) return &float_to_int;
  if (ptx::is_float(from)) {
    if (integral != Rounding::None && from != to) return nullptr;
    switch (to) {
      case Type::F16: return &convert_float<Half>;
      case Type::BF16: return &convert_float<Bfloat>;
      case Type::F32: return &convert_float<float>;
      default: return &convert_float<double>;
    }
  }
  switch (to) {
    case Type::F16: return &int_to_float<Half>;
    case Type::BF16: return &int_to_float<Bfloat>;
    case Type::F32: return &int_to_float<float>;
    default: return &int_to_float<double>;
  }
}

}  // namespace

uint64_t float_literal(uint64_t bits, bool is_f32, Type to) {
  const double v = is_f32 ? double(std::bit_cast<float>(uint32_t(bits))) : std::bit_cast<double>(bits);
  switch (to) {
    case Type::F16: return round_to<Half>(v, Rounding::Nearest).bits;
    case Type::BF16: return round_to<Bfloat>(v, Rounding::Nearest).bits;
    case Type::F32: return is_f32 ? bits : bits_of(round_to<float>(v, Rounding::Nearest));
    default: return is_f32 ? bits_of(v) : bits;
  }
}

Handler float_handler(const Inst& inst, Step* s) {
  switch (inst.op) {
    case Op::Cvt: return conversion_handler(inst, s);
    case Op::Set: case Op::Setp: return comparison_handler(inst, s);
    case Op::Slct: return select_handler(inst, s);
    case Op::Testp: {
      static constexpr Mod kTests[] = {Mod::Finite, Mod::Infinite, Mod::Number, Mod::Notanumber, Mod::Normal, Mod::Subnormal};
      const Mod test = inst.mods.first_of(kTests);
      if (test == Mod::Count) return nullptr;
      s->mode = uint8_t(test);
      return inst.type == Type::F32 ? &class_test<float> : &class_test<double>;
    }
    default: return arithmetic_handler(inst, s);
  }
}

}  // namespace gw::interp
