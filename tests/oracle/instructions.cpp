// What each instruction does, after the "Semantics" blocks of the PTX ISA manual. Where the manual leaves a result open, the engine's contract decides:
// x / 0 = ~0, x % 0 = x, INT_MIN / -1 = INT_MIN, INT_MIN % -1 = 0.
#include <algorithm>
#include <cmath>

#include "executor.h"
#include "planted_bugs.h"

namespace gwref {

namespace {
using u128 = unsigned __int128;
using i128 = __int128;

uint64_t sign_bit(unsigned bits) { return 1ull << (bits - 1); }

// Two planted bugs that need to know where a value comes from.
bool in_upper_half(const Thread& t) { return t.lane >= 16; }
}  // namespace

bool Launch::step(Block& b, Thread& t) {
  Frame& f = t.frame();
  if (f.pc >= f.function->body.size()) return return_from(t);
  const Instruction& in = f.function->body[f.pc];
  if (++steps_ > options_.max_steps) throw Fault(kernel_.name + ": gave up after " + std::to_string(options_.max_steps) + " instructions (endless loop?)");
  ++in.count;
  ++f.pc;
  if (in.guard >= 0) {
    bool taken = bool(f.registers[size_t(in.guard)] & 1) != in.guard_negated;
    if (planted(Bug::LaneMask) && t.lane == 31 && in.op != Opcode::Bra && steps_ % 13 == 0) taken = true;
    if (!taken) return true;
  }

  switch (in.op) {
    case Opcode::Add: case Opcode::Sub: case Opcode::Mul: case Opcode::Mad: case Opcode::Div:
      in.type.is_float() ? float_arithmetic(b, t, in) : integer_arithmetic(b, t, in);
      return true;
    case Opcode::Rem: case Opcode::Mul24: case Opcode::Mad24: case Opcode::Sad:
      integer_arithmetic(b, t, in);
      return true;
    case Opcode::Addc: case Opcode::Subc: case Opcode::Madc:
      carry_arithmetic(b, t, in);
      return true;
    case Opcode::Fma: case Opcode::Sqrt: case Opcode::Rcp: case Opcode::Rsqrt: case Opcode::Sin: case Opcode::Cos: case Opcode::Lg2:
    case Opcode::Ex2: case Opcode::Tanh:
      float_arithmetic(b, t, in);
      return true;
    case Opcode::Abs: case Opcode::Neg: abs_neg(b, t, in); return true;
    case Opcode::Min: case Opcode::Max: min_max(b, t, in); return true;
    case Opcode::And: case Opcode::Or: case Opcode::Xor: case Opcode::Not: case Opcode::Cnot: case Opcode::Shl: case Opcode::Shr: case Opcode::Shf:
    case Opcode::Lop3: case Opcode::Popc: case Opcode::Clz: case Opcode::Bfind: case Opcode::Brev: case Opcode::Copysign:
      bit_operation(b, t, in);
      return true;
    case Opcode::Bfe: case Opcode::Bfi: case Opcode::Bmsk: case Opcode::Szext: case Opcode::Fns: case Opcode::Dp4a: case Opcode::Dp2a:
      bit_field(b, t, in);
      return true;
    case Opcode::Set: case Opcode::Setp: case Opcode::Selp: case Opcode::Slct: case Opcode::Testp: case Opcode::Isspacep:
      compare_and_select(b, t, in);
      return true;
    case Opcode::Cvt: case Opcode::Cvta: convert(b, t, in); return true;
    case Opcode::Mov: move(b, t, in); return true;
    case Opcode::Prmt: permute(b, t, in); return true;
    case Opcode::Ld: load(b, t, in); return true;
    case Opcode::St: store(b, t, in); return true;
    case Opcode::Atom: case Opcode::Red: atomic(b, t, in); return true;
    case Opcode::Nop: case Opcode::Fence: return true;

    case Opcode::Bra: f.pc = size_t(in.target); return true;
    case Opcode::Brx: {
      uint64_t index = read(b, t, in.args[0], kU32);
      if (index >= in.targets.size()) fault(b, t, in, "branch index " + std::to_string(index) + " is out of range");
      f.pc = size_t(in.targets[index]);
      return true;
    }
    case Opcode::Call: return call(b, t, in);
    case Opcode::Ret: return return_from(t);
    case Opcode::Exit:
      t.stack.clear();
      t.state = Thread::State::Finished;
      return false;
    case Opcode::Trap: fault(b, t, in, "trap");

    case Opcode::Bar:
      if (!in.has(Mod::Warp)) {
        bool in_tail = t.index >= b.threads.size() / 16 * 16;
        if (planted(Bug::TailBarrier) && in_tail && !in.has(Mod::Red)) return true;
        if (in.has(Mod::Red)) t.barrier_predicate = read(b, t, in.args.back(), kPred);
        t.waiting_at = &in;
        t.state = Thread::State::AtBarrier;
        return false;
      }
      t.member_mask = uint32_t(read(b, t, in.args[0], kU32));
      t.waiting_at = &in;
      t.state = Thread::State::AtWarpOp;
      return false;
    case Opcode::Shfl: case Opcode::Vote: case Opcode::Match: case Opcode::ActiveMask: case Opcode::Redux:
      t.member_mask = in.has(Mod::Sync) ? uint32_t(read(b, t, in.args.back(), kU32)) : ~0u;
      t.waiting_at = &in;
      t.state = Thread::State::AtWarpOp;
      return false;
  }
  fault(b, t, in, "instruction not implemented");
}

// ---- integers -------------------------------------------------------------------------------------------------------

void Launch::integer_arithmetic(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type;
  const unsigned w = type.bits;
  uint64_t x = read(b, t, in.args.at(1), type), y = read(b, t, in.args.at(2), type);

  if (type.lanes > 1) {
    if (in.op != Opcode::Add && in.op != Opcode::Sub) fault(b, t, in, "packed integers support only add and sub");
    uint64_t out = 0;
    for (unsigned shift = 0; shift < type.width(); shift += w) {
      uint64_t r = in.op == Opcode::Add ? (x >> shift) + (y >> shift) : (x >> shift) - (y >> shift);
      out |= (r & low_mask(w)) << shift;
    }
    return write(t, in.args[0], out, type);
  }

  const int64_t sx = type.is_signed() ? sign_extend(x, w) : int64_t(x), sy = type.is_signed() ? sign_extend(y, w) : int64_t(y);
  uint64_t r = 0;
  switch (in.op) {
    case Opcode::Add:
    case Opcode::Sub:
      r = in.op == Opcode::Add ? x + y : x - y;
      if (in.has(Mod::Cc)) t.frame().carry = in.op == Opcode::Add ? (u128(x) + y) >> w & 1 : x < y;
      if (in.has(Mod::Sat)) r = uint64_t(std::clamp<int64_t>(in.op == Opcode::Add ? sx + sy : sx - sy, INT32_MIN, INT32_MAX));
      break;
    case Opcode::Div:
      if (y == 0) r = low_mask(w);
      else if (type.is_signed()) r = sy == -1 ? 0 - x : uint64_t(sx / sy);
      else r = x / y;
      break;
    case Opcode::Rem:
      if (y == 0) r = x;
      else if (type.is_signed()) r = sy == -1 ? 0 : uint64_t(sx % sy);
      else r = x % y;
      if (planted(Bug::RemFloor) && type.is_signed() && y != 0 && r != 0 && (sx < 0) != (sy < 0)) r += y;
      break;
    case Opcode::Sad:
      r = (type.is_signed() ? sx < sy : x < y) ? y - x : x - y;
      r += read(b, t, in.args.at(3), type);
      break;
    case Opcode::Mul24:
    case Opcode::Mad24: {
      auto low24 = [&](uint64_t v) { return type.is_signed() ? sign_extend(v & 0xffffff, 24) : int64_t(v & 0xffffff); };
      int64_t p = low24(x) * low24(y);
      r = uint64_t(in.has(Mod::Hi) ? p >> 16 : p);
      if (in.op == Opcode::Mad24) r += read(b, t, in.args.at(3), type);
      break;
    }
    case Opcode::Mul:
    case Opcode::Mad: {
      u128 p = type.is_signed() ? u128(i128(sx) * i128(sy)) : u128(x) * u128(y);
      if (planted(Bug::MulHiSigned) && in.has(Mod::Hi) && w == 32) p = u128(i128(sign_extend(x, w)) * i128(sign_extend(y, w)));
      if (planted(Bug::StridedCache) && w == 32 && in_upper_half(t) && (x == t.lane && y == 3)) p = x + 32;
      if (in.has(Mod::Wide)) {
        Type wide{type.cls, uint8_t(2 * w)};
        r = uint64_t(p) + (in.op == Opcode::Mad ? read(b, t, in.args.at(3), wide) : 0);
        return write(t, in.args[0], r, wide);
      }
      r = in.has(Mod::Hi) ? uint64_t(p >> w) : uint64_t(p);
      if (in.op == Opcode::Mad) {
        uint64_t c = read(b, t, in.args.at(3), type);
        if (in.has(Mod::Cc)) t.frame().carry = (u128(r & low_mask(w)) + c) >> w & 1;
        r += c;
      }
      break;
    }
    default: fault(b, t, in, "not an integer instruction");
  }
  write(t, in.args[0], r, type);
}

void Launch::carry_arithmetic(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type;
  const unsigned w = type.bits;
  uint64_t x = read(b, t, in.args.at(1), type), y = read(b, t, in.args.at(2), type);
  bool& carry = t.frame().carry;
  u128 sum;
  if (in.op == Opcode::Subc) {
    sum = u128(x) - y - carry;
    if (in.has(Mod::Cc)) carry = u128(x) < u128(y) + carry;
    return write(t, in.args[0], uint64_t(sum), type);
  }
  if (in.op == Opcode::Madc) {
    u128 p = type.is_signed() ? u128(i128(sign_extend(x, w)) * i128(sign_extend(y, w))) : u128(x) * y;
    x = uint64_t(in.has(Mod::Hi) ? p >> w : p) & low_mask(w);
    y = read(b, t, in.args.at(3), type);
  }
  sum = u128(x) + y + carry;
  if (in.has(Mod::Cc)) carry = sum >> w & 1;
  write(t, in.args[0], uint64_t(sum), type);
}

// ---- bits -----------------------------------------------------------------------------------------------------------

void Launch::bit_operation(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type;
  const unsigned w = type.bits;
  auto arg = [&](size_t k) { return read(b, t, in.args.at(k), type); };
  auto amount = [&](size_t k) { return uint32_t(read(b, t, in.args.at(k), kU32)); };
  const uint64_t x = arg(1);
  switch (in.op) {
    case Opcode::And: return write(t, in.args[0], x & arg(2), type);
    case Opcode::Or: return write(t, in.args[0], x | arg(2), type);
    case Opcode::Xor: return write(t, in.args[0], x ^ arg(2), type);
    case Opcode::Not: return write(t, in.args[0], type.is_predicate() ? !x : ~x, type);
    case Opcode::Cnot: return write(t, in.args[0], x == 0, type);
    case Opcode::Copysign: return write(t, in.args[0], (x & sign_bit(w)) | (arg(2) & ~sign_bit(w)), type);
    case Opcode::Shl: {
      uint32_t n = amount(2);
      if (planted(Bug::ShlWraps)) n &= w - 1;
      return write(t, in.args[0], n >= w ? 0 : x << n, type);
    }
    case Opcode::Shr: {
      uint32_t n = amount(2);
      if (type.is_signed()) {
        if (planted(Bug::ShrWraps)) n &= w - 1;
        return write(t, in.args[0], uint64_t(sign_extend(x, w) >> std::min(n, 63u)), type);
      }
      return write(t, in.args[0], n >= w ? 0 : x >> n, type);
    }
    case Opcode::Shf: {
      uint32_t n = in.has(Mod::Clamp) ? std::min(amount(3), 32u) : amount(3) & 31;
      uint64_t pair = arg(2) << 32 | x;
      return write(t, in.args[0], in.has(Mod::Hi) ? pair << n >> 32 : pair >> n, type);
    }
    case Opcode::Lop3: {
      uint64_t y = arg(2), z = arg(3), table = read(b, t, in.args.at(4), kU32), r = 0;
      for (unsigned k = 0; k < 32; ++k) {
        unsigned index = unsigned((x >> k & 1) << 2 | (y >> k & 1) << 1 | (z >> k & 1));
        r |= (table >> index & 1) << k;
      }
      write(t, in.args[0], r, type);
      if (in.args.size() > 5) {
        bool q = read(b, t, in.args[5], kPred);
        write_predicate(t, in.args[0].second_reg, in.has(Mod::Or) ? r != 0 || q : r != 0 && q);
      }
      return;
    }
    case Opcode::Popc: return write(t, in.args[0], uint64_t(__builtin_popcountll(x)), kU32);
    case Opcode::Clz: return write(t, in.args[0], x ? uint64_t(__builtin_clzll(x)) - (64 - w) : w, kU32);
    case Opcode::Bfind: {  // position of the highest bit that differs from the sign
      uint64_t v = type.is_signed() && (x & sign_bit(w)) ? ~x & low_mask(w) : x;
      uint32_t position = v ? 63 - uint32_t(__builtin_clzll(v)) : ~0u;
      if (in.has(Mod::ShiftAmt) && v) position = w - 1 - position;
      return write(t, in.args[0], position, kU32);
    }
    case Opcode::Brev: {
      uint64_t r = 0;
      for (unsigned k = 0; k < w; ++k) r |= (x >> k & 1) << (w - 1 - k);
      return write(t, in.args[0], r, type);
    }
    default: fault(b, t, in, "not a bit operation");
  }
}

void Launch::bit_field(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type;
  const unsigned w = type.bits;
  auto u32 = [&](size_t k) { return uint32_t(read(b, t, in.args.at(k), kU32)); };
  switch (in.op) {
    case Opcode::Bfe: {
      uint64_t x = read(b, t, in.args.at(1), type), r = 0;
      unsigned position = u32(2) & 255, length = u32(3) & 255, msb = w - 1;
      bool fill = type.is_signed() && length && (x >> std::min(position + length - 1, msb) & 1);
      for (unsigned k = 0; k <= msb; ++k) {
        bool bit = k < length && position + k <= msb ? x >> (position + k) & 1 : fill;
        r |= uint64_t(bit) << k;
      }
      return write(t, in.args[0], r, type);
    }
    case Opcode::Bfi: {
      uint64_t field = read(b, t, in.args.at(1), type), r = read(b, t, in.args.at(2), type);
      unsigned position = u32(3) & 255, length = u32(4) & 255;
      for (unsigned k = 0; k < length && position + k < w; ++k) r = (r & ~(1ull << (position + k))) | (field >> k & 1) << (position + k);
      return write(t, in.args[0], r, type);
    }
    case Opcode::Bmsk: {  // ones from bit `start`, `length` of them
      uint32_t start = u32(1), length = u32(2);
      if (in.has(Mod::Wrap)) start &= 31, length &= 31;
      uint64_t ones = length >= 32 ? 0xffffffffull : low_mask(length);
      return write(t, in.args[0], start >= 32 ? 0 : ones << start, kU32);
    }
    case Opcode::Szext: {
      uint32_t x = uint32_t(read(b, t, in.args.at(1), type)), n = u32(2);
      if (in.has(Mod::Wrap)) n &= 31;
      if (n >= 32) return write(t, in.args[0], x, kU32);
      uint32_t kept = x & uint32_t(low_mask(n));
      bool negative = type.is_signed() && n && (x >> (n - 1) & 1);
      return write(t, in.args[0], negative ? kept | ~uint32_t(low_mask(n)) : kept, kU32);
    }
    case Opcode::Fns: {  // position of the |offset|-th set bit at or after (before) `base`
      uint32_t mask = u32(1), base = u32(2), r = ~0u;
      int32_t offset = int32_t(u32(3));
      if (offset == 0) {
        if (base < 32 && (mask >> base & 1)) r = base;
      } else {
        int remaining = std::abs(offset), direction = offset > 0 ? 1 : -1;
        for (int64_t position = base; position >= 0 && position < 32; position += direction)
          if ((mask >> position & 1) && --remaining == 0) {
            r = uint32_t(position);
            break;
          }
      }
      return write(t, in.args[0], r, kU32);
    }
    case Opcode::Dp4a:
    case Opcode::Dp2a: {
      uint32_t x = u32(1), y = u32(2);
      int64_t sum = u32(3);
      auto part = [](uint32_t v, unsigned at, unsigned bits, bool is_signed) {
        uint64_t p = v >> at & low_mask(bits);
        return is_signed ? sign_extend(p, bits) : int64_t(p);
      };
      if (in.op == Opcode::Dp4a) {
        for (unsigned k = 0; k < 4; ++k) sum += part(x, 8 * k, 8, in.type.is_signed()) * part(y, 8 * k, 8, in.type2.is_signed());
      } else {
        unsigned half = in.has(Mod::Hi) ? 16 : 0;
        for (unsigned k = 0; k < 2; ++k) sum += part(x, 16 * k, 16, in.type.is_signed()) * part(y, half + 8 * k, 8, in.type2.is_signed());
      }
      return write(t, in.args[0], uint64_t(sum), kU32);
    }
    default: fault(b, t, in, "not a bit field operation");
  }
}

// ---- floating point -------------------------------------------------------------------------------------------------

Real Launch::float_operand(const Block& b, Thread& t, const Instruction& in, size_t arg, unsigned lane) const {
  Type e = in.type.lane();
  Real x = decode(read(b, t, in.args.at(arg), in.type) >> (lane * e.bits) & low_mask(e.bits), e);
  return flushes(in, e) ? flush_subnormal(x, e) : x;
}

// Rounds, flushes and saturates the result of each lane, in this order.
template <class F>
void Launch::for_float_lanes(Thread& t, const Instruction& in, F compute) {
  Type e = in.type.lane();
  uint64_t out = 0;
  for (unsigned lane = 0; lane < in.type.lanes; ++lane) {
    Real x = round_to(compute(lane, e), e, in.rounding);
    if (flushes(in, e)) x = flush_subnormal(x, e);
    if (in.has(Mod::Sat)) x = !(x > 0) ? 0 : std::min<Real>(x, 1);  // NaN and -0 become +0
    out |= (encode(x, e) & low_mask(e.bits)) << (lane * e.bits);
  }
  write(t, in.args[0], out, in.type);
}

void Launch::float_arithmetic(Block& b, Thread& t, const Instruction& in) {
  auto arg = [&](size_t k, unsigned lane) { return float_operand(b, t, in, k, lane); };
  auto apply = [&](Arith op, unsigned operands) {
    for_float_lanes(t, in, [&](unsigned lane, Type e) {
      Real x = arg(1, lane), y = operands > 1 ? arg(2, lane) : 0, z = operands > 2 ? arg(3, lane) : 0;
      return arithmetic(op, x, y, z, e, in.rounding);
    });
  };
  // The approximations are computed exactly and rounded: better than any GPU, so comparisons need the tolerance of the manual.
  auto approximate = [&](Real (*f)(Real)) {
    for_float_lanes(t, in, [&](unsigned lane, Type) { return f(arg(1, lane)); });
  };
  switch (in.op) {
    case Opcode::Add: return apply(Arith::Add, 2);
    case Opcode::Sub: return apply(Arith::Sub, 2);
    case Opcode::Mul: return apply(Arith::Mul, 2);
    case Opcode::Div: return apply(Arith::Div, 2);
    case Opcode::Sqrt: return apply(Arith::Sqrt, 1);
    case Opcode::Mad: case Opcode::Fma: return apply(Arith::Fma, 3);
    case Opcode::Rcp:
      if (in.type.bits == 64 && in.has(Mod::Approx)) {  // .approx.ftz.f64: the upper 32 bits of the result, the rest is zero
        return for_float_lanes(t, in, [&](unsigned lane, Type e) {
          Real y = flush_subnormal(round_to(1 / arg(1, lane), e, Rounding::Nearest), e);
          return std::isfinite(y) ? decode(encode(y, e) & ~0xffffffffull, e) : y;
        });
      }
      return for_float_lanes(t, in, [&](unsigned lane, Type e) { return arithmetic(Arith::Div, 1, arg(1, lane), 0, e, in.rounding); });
    case Opcode::Rsqrt: return approximate([](Real x) -> Real { return x == 0 ? copysignl(INFINITY, x) : 1 / sqrtl(x); });
    case Opcode::Sin: return approximate(sinl);
    case Opcode::Cos: return approximate(cosl);
    case Opcode::Lg2: return approximate(log2l);
    case Opcode::Ex2: return approximate(exp2l);
    case Opcode::Tanh: return approximate(tanhl);
    default: fault(b, t, in, "not a floating-point instruction");
  }
}

void Launch::abs_neg(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type;
  uint64_t x = read(b, t, in.args.at(1), type);
  if (!type.is_float()) {
    if (in.op == Opcode::Neg || sign_extend(x, type.bits) < 0) x = 0 - x;
    return write(t, in.args[0], x, type);
  }
  // Sign bit operations: they keep the payload of a NaN.
  Type e = type.lane();
  uint64_t out = 0;
  for (unsigned shift = 0; shift < type.width(); shift += e.bits) {
    uint64_t v = x >> shift & low_mask(e.bits);
    if (in.has(Mod::Ftz) && flush_subnormal(decode(v, e), e) == 0) v &= sign_bit(e.bits);
    v = in.op == Opcode::Abs ? v & ~sign_bit(e.bits) : v ^ sign_bit(e.bits);
    out |= v << shift;
  }
  write(t, in.args[0], out, type);
}

void Launch::min_max(Block& b, Thread& t, const Instruction& in) {
  const Type type = in.type, e = type.lane();
  const bool is_min = in.op == Opcode::Min;
  uint64_t out = 0;
  for (unsigned lane = 0; lane < type.lanes; ++lane) {
    unsigned shift = lane * e.bits;
    uint64_t r;
    if (type.is_float()) {
      Real x = float_operand(b, t, in, 1, lane), y = float_operand(b, t, in, 2, lane);
      bool negative = std::signbit(x) != std::signbit(y);
      if (in.has(Mod::Abs)) x = fabsl(x), y = fabsl(y);
      Real z = is_min ? float_min(x, y) : float_max(x, y);
      if (in.has(Mod::NaN) && (std::isnan(x) || std::isnan(y))) z = NAN;
      if (in.has(Mod::XorSign) && !std::isnan(z)) z = copysignl(z, negative ? -1 : 1);
      r = encode(z, e);
    } else {
      uint64_t x = read(b, t, in.args.at(1), type) >> shift & low_mask(e.bits), y = read(b, t, in.args.at(2), type) >> shift & low_mask(e.bits);
      bool less = type.is_signed() ? sign_extend(x, e.bits) < sign_extend(y, e.bits) : x < y;
      r = less == is_min ? x : y;
    }
    out |= (r & low_mask(e.bits)) << shift;
  }
  write(t, in.args[0], out, type);
}

// ---- comparisons ----------------------------------------------------------------------------------------------------

bool Launch::compare(const Instruction& in, Type type, uint64_t a, uint64_t b) const {
  bool less, equal, unordered = false;
  if (type.is_float()) {
    Real x = decode(a, type), y = decode(b, type);
    if (flushes(in, type)) x = flush_subnormal(x, type), y = flush_subnormal(y, type);
    unordered = std::isnan(x) || std::isnan(y);
    less = x < y;
    equal = x == y;
  } else {
    less = type.is_signed() ? sign_extend(a, type.bits) < sign_extend(b, type.bits) : a < b;
    equal = a == b;
  }
  const bool greater = !unordered && !less && !equal;
  if (in.has(Mod::Eq)) return equal;
  if (in.has(Mod::Ne)) return !unordered && !equal;
  if (in.has(Mod::Lt) || in.has(Mod::Lo)) return less;
  if (in.has(Mod::Le) || in.has(Mod::Ls)) return less || equal;
  if (in.has(Mod::Gt) || in.has(Mod::Hi)) return greater;
  if (in.has(Mod::Ge) || in.has(Mod::Hs)) return greater || equal;
  if (in.has(Mod::Num)) return !unordered;
  if (in.has(Mod::IsNan)) return unordered;
  if (planted(Bug::UnorderedCompare) && unordered) return false;
  if (in.has(Mod::Equ)) return unordered || equal;
  if (in.has(Mod::Neu)) return unordered || !equal;
  if (in.has(Mod::Ltu)) return unordered || less;
  if (in.has(Mod::Leu)) return unordered || less || equal;
  if (in.has(Mod::Gtu)) return unordered || greater;
  if (in.has(Mod::Geu)) return unordered || greater || equal;
  throw Error("no comparison in '" + in.text + "'");
}

void Launch::compare_and_select(Block& b, Thread& t, const Instruction& in) {
  auto combine = [&](bool r, size_t arg) {  // the optional third operand: .and .or .xor with a predicate
    if (in.args.size() <= arg) return r;
    bool c = read(b, t, in.args[arg], kPred);
    return in.has(Mod::And) ? r && c : in.has(Mod::Or) ? r || c : r != c;
  };
  switch (in.op) {
    case Opcode::Set: {
      if (in.type2.lanes > 1) fault(b, t, in, "packed comparison not implemented");
      bool r = combine(compare(in, in.type2, read(b, t, in.args.at(1), in.type2), read(b, t, in.args.at(2), in.type2)), 3);
      return write(t, in.args[0], !r ? 0 : in.type.is_float() ? 0x3f800000 : 0xffffffff, in.type);
    }
    case Opcode::Setp: {
      if (in.type.lanes == 2) {  // p belongs to the low half, q to the high half
        uint64_t x = read(b, t, in.args.at(1), in.type), y = read(b, t, in.args.at(2), in.type);
        write_predicate(t, in.args[0].reg, combine(compare(in, in.type.lane(), x & 0xffff, y & 0xffff), 3));
        return write_predicate(t, in.args[0].second_reg, combine(compare(in, in.type.lane(), x >> 16, y >> 16), 3));
      }
      bool r = compare(in, in.type, read(b, t, in.args.at(1), in.type), read(b, t, in.args.at(2), in.type));
      bool p = combine(r, 3), q = combine(!r, 3);
      write_predicate(t, in.args[0].reg, p);
      return write_predicate(t, in.args[0].second_reg, q);
    }
    case Opcode::Selp: return write(t, in.args[0], read(b, t, in.args.at(read(b, t, in.args.at(3), kPred) ? 1 : 2), in.type), in.type);
    case Opcode::Slct: {
      bool not_negative;
      if (in.type2.is_float()) {
        Real c = decode(read(b, t, in.args.at(3), in.type2), in.type2);
        if (flushes(in, in.type2)) c = flush_subnormal(c, in.type2);
        not_negative = c >= 0;
      } else {
        not_negative = int32_t(read(b, t, in.args.at(3), kU32)) >= 0;
      }
      return write(t, in.args[0], read(b, t, in.args.at(not_negative ? 1 : 2), in.type), in.type);
    }
    case Opcode::Testp: {
      Real x = decode(read(b, t, in.args.at(1), in.type), in.type);
      bool subnormal = x != 0 && flush_subnormal(x, in.type) == 0, r;
      if (in.has(Mod::Finite)) r = std::isfinite(x);
      else if (in.has(Mod::Infinite)) r = std::isinf(x);
      else if (in.has(Mod::Number)) r = !std::isnan(x);
      else if (in.has(Mod::NotANumber)) r = std::isnan(x);
      else if (in.has(Mod::Normal)) r = std::isfinite(x) && x != 0 && !subnormal;
      else r = subnormal;
      return write_predicate(t, in.args[0].reg, r);
    }
    case Opcode::Isspacep: {
      uint64_t window = read(b, t, in.args.at(1), kU64) & kWindowMask;
      bool r = in.space == Space::Shared  ? window == kSharedWindow
               : in.space == Space::Local ? window == kLocalWindow
                                          : window != kSharedWindow && window != kLocalWindow;
      return write_predicate(t, in.args[0].reg, r);
    }
    default: fault(b, t, in, "not a comparison");
  }
}

// ---- conversions ----------------------------------------------------------------------------------------------------

void Launch::convert_from_float(Block& b, Thread& t, const Instruction& in) {
  const Type to = in.type, from = in.type2;
  // .ftz concerns f32 operands and results only, also in conversions between f32 and f16.
  auto flush = [&](Real x, Type type) { return type.bits == 32 && flushes(in, type) ? flush_subnormal(x, type) : x; };
  Real x = flush(decode(read(b, t, in.args.at(1), from), from), from);

  if (to.is_float()) {
    if (in.to_integer) x = round_to_integral(x, in.rounding);
    else x = round_to(x, to, in.rounding);
    x = flush(x, to);
    if (in.has(Mod::Sat)) x = !(x > 0) ? 0 : std::min<Real>(x, 1);
    return write(t, in.args[0], encode(x, to), to);
  }

  if (std::isnan(x)) {
    bool gives_zero = from.bits != 64 && to.bits != 64;
    if (planted(Bug::CvtNan)) gives_zero = false;
    return write(t, in.args[0], gives_zero ? 0 : sign_bit(to.bits), to);
  }
  // Out-of-range values saturate, with or without .sat.
  Real lowest = to.is_signed() ? -scalbnl(1, to.bits - 1) : 0;
  Real highest = scalbnl(1, to.is_signed() ? to.bits - 1 : to.bits) - 1;
  x = std::clamp(round_to_integral(x, in.to_integer ? in.rounding : Rounding::Zero), lowest, highest);
  write(t, in.args[0], to.is_signed() ? uint64_t(int64_t(x)) : uint64_t(x), to);
}

void Launch::convert(Block& b, Thread& t, const Instruction& in) {
  if (in.op == Opcode::Cvta) {
    uint64_t v = read(b, t, in.args.at(1), kU64);
    uint64_t window = in.space == Space::Shared ? kSharedWindow : in.space == Space::Local ? kLocalWindow : in.space == Space::Param ? kParamWindow : 0;
    if (window) v = in.has(Mod::To) ? v & ~kWindowMask : v | window;
    return write(t, in.args[0], v, kU64);
  }
  const Type to = in.type, from = in.type2;
  if (from.is_float()) return convert_from_float(b, t, in);
  uint64_t bits = read(b, t, in.args.at(1), from);
  i128 x = from.is_signed() ? i128(sign_extend(bits, from.bits)) : i128(bits);
  if (to.is_float()) {
    Real y = Real(x);
    if (planted(Bug::DoubleRounding) && from.bits == 64 && to.bits == 32) y = round_to(y, {TypeClass::Float, 64}, Rounding::Nearest);
    y = round_to(y, to, in.rounding);
    if (in.has(Mod::Sat)) y = std::clamp<Real>(y, 0, 1);
    return write(t, in.args[0], encode(y, to), to);
  }
  if (in.has(Mod::Sat)) {
    i128 lowest = to.is_signed() ? -(i128(1) << (to.bits - 1)) : 0;
    i128 highest = (i128(1) << (to.is_signed() ? to.bits - 1 : to.bits)) - 1;
    x = x < lowest ? lowest : x > highest ? highest : x;
  }
  write(t, in.args[0], uint64_t(x), to);
}

// ---- data movement --------------------------------------------------------------------------------------------------

void Launch::move(Block& b, Thread& t, const Instruction& in) {
  const Operand &to = in.args.at(0), &from = in.args.at(1);
  const bool unpack = to.kind == Operand::Kind::List, pack = from.kind == Operand::Kind::List;
  if (!unpack && !pack) return write(t, to, read(b, t, from, in.type), in.type);
  size_t parts = unpack ? to.list.size() : from.list.size();
  Type part{TypeClass::Bits, uint8_t(in.type.width() / parts)};
  if (unpack) {
    uint64_t v = read(b, t, from, in.type);
    for (size_t k = 0; k < parts; ++k) write(t, to.list[k], v >> (k * part.bits), part);
  } else {
    uint64_t v = 0;
    for (size_t k = 0; k < parts; ++k) v |= read(b, t, from.list[k], part) << (k * part.bits);
    write(t, to, v, in.type);
  }
}

void Launch::permute(Block& b, Thread& t, const Instruction& in) {
  uint64_t bytes = read(b, t, in.args.at(2), kU32) << 32 | read(b, t, in.args.at(1), kU32);
  uint32_t control = uint32_t(read(b, t, in.args.at(3), kU32)), s = control & 3, r = 0;
  for (uint32_t k = 0; k < 4; ++k) {
    uint32_t select;  // bits 0-2: which byte; bit 3: replicate its sign
    if (in.has(Mod::F4e)) select = k + s;
    else if (in.has(Mod::B4e)) select = (s - k) & 7;
    else if (in.has(Mod::Rc8)) select = s;
    else if (in.has(Mod::Ecl)) select = std::max(k, s);
    else if (in.has(Mod::Ecr)) select = std::min(k, s);
    else if (in.has(Mod::Rc16)) select = (s & 1) * 2 + (k & 1);
    else select = control >> (4 * k) & 15;
    uint32_t byte = uint32_t(bytes >> (8 * (select & 7)) & 255);
    if (select & 8) byte = byte & 128 ? 255 : 0;
    r |= byte << (8 * k);
  }
  write(t, in.args[0], r, kU32);
}

void Launch::load(Block& b, Thread& t, const Instruction& in) {
  uint64_t address = address_of(t, in.args.at(1));
  const unsigned bytes = in.type.bytes();
  if (in.vector > 1 && address % (bytes * in.vector)) fault(b, t, in, "misaligned vector load");
  if (in.vector > 1 && in.args[0].list.size() != in.vector) fault(b, t, in, "wrong number of destinations");
  uint64_t values[4] = {};
  for (unsigned k = 0; k < in.vector; ++k) std::memcpy(&values[k], memory(b, t, in, in.space, address + k * bytes, bytes, Access::Read), bytes);
  for (unsigned k = 0; k < in.vector; ++k) {
    uint64_t v = values[k];
    if (planted(Bug::LoadSignExtends) && bytes == 1 && !in.type.is_signed()) v = uint64_t(sign_extend(v, 8));
    Type type = planted(Bug::LoadSignExtends) && bytes == 1 ? Type{TypeClass::Bits, 64} : in.type;
    write(t, in.vector > 1 ? in.args[0].list[k] : in.args[0], v, type);
  }
}

void Launch::store(Block& b, Thread& t, const Instruction& in) {
  uint64_t address = address_of(t, in.args.at(0));
  const unsigned bytes = in.type.bytes();
  if (in.vector > 1 && address % (bytes * in.vector)) fault(b, t, in, "misaligned vector store");
  if (in.vector > 1 && in.args.at(1).list.size() != in.vector) fault(b, t, in, "wrong number of sources");
  for (unsigned k = 0; k < in.vector; ++k) {
    uint64_t v = read(b, t, in.vector > 1 ? in.args[1].list[k] : in.args.at(1), in.type);
    std::memcpy(memory(b, t, in, in.space, address + k * bytes, bytes, Access::Write, &v), &v, bytes);
  }
}

uint64_t Launch::atomic_result(const Instruction& in, uint64_t old, uint64_t x, uint64_t desired) {
  const Type type = in.type;
  if (in.has(Mod::Exch)) return x;
  if (in.has(Mod::Cas)) return old == x ? desired : old;
  if (in.has(Mod::Add)) {
    if (!type.is_float()) return old + x;
    return encode(arithmetic(Arith::Add, decode(old, type), decode(x, type), 0, type, Rounding::Nearest), type);
  }
  if (in.has(Mod::Inc)) return old >= x ? 0 : old + 1;
  if (in.has(Mod::Dec)) return old == 0 || old > x ? x : old - 1;
  if (in.has(Mod::Min) || in.has(Mod::Max)) {
    const bool is_min = in.has(Mod::Min);
    if (type.is_float()) return encode((is_min ? float_min : float_max)(decode(old, type), decode(x, type)), type);
    bool less = type.is_signed() ? sign_extend(old, type.bits) < sign_extend(x, type.bits) : old < x;
    return less == is_min ? old : x;
  }
  if (in.has(Mod::And)) return old & x;
  if (in.has(Mod::Or)) return old | x;
  if (in.has(Mod::Xor)) return old ^ x;
  throw Error("no operation in '" + in.text + "'");
}

void Launch::atomic(Block& b, Thread& t, const Instruction& in) {
  const bool returns_old = in.op == Opcode::Atom;
  const size_t at = returns_old ? 1 : 0;
  const unsigned bytes = in.type.bytes();
  uint8_t* p = memory(b, t, in, in.space, address_of(t, in.args.at(at)), bytes, Access::Atomic);
  uint64_t old = 0;
  std::memcpy(&old, p, bytes);
  uint64_t x = read(b, t, in.args.at(at + 1), in.type), desired = in.has(Mod::Cas) ? read(b, t, in.args.at(at + 2), in.type) : 0;
  uint64_t updated = atomic_result(in, old, x, desired);
  ++stats_.atomics;
  bool lost = (planted(Bug::LostAtomic) && stats_.atomics % 97 == 0) || (planted(Bug::LostUnlock) && in.has(Mod::Cas) && old != x && steps_ % 2);
  if (!lost) std::memcpy(p, &updated, bytes);
  if (planted(Bug::LostUnlock) && lost) old = x;  // the waiting lane believes that it got the lock
  if (returns_old) write(t, in.args[0], old, in.type);
}

}  // namespace gwref
