#include "ptx/ast.h"

#include "base/types.h"

namespace gw::ptx {

Rounding Inst::rounding() const {
  static constexpr Mod kModes[] = {Mod::Rn, Mod::Rna, Mod::Rz, Mod::Rm, Mod::Rp};
  switch (mods.first_of(kModes)) {
    case Mod::Rn: return Rounding::Nearest;
    case Mod::Rna: return Rounding::NearestAway;
    case Mod::Rz: return Rounding::Zero;
    case Mod::Rm: return Rounding::Down;
    case Mod::Rp: return Rounding::Up;
    default: return Rounding::None;
  }
}

Rounding Inst::integer_rounding() const {
  static constexpr Mod kModes[] = {Mod::Rni, Mod::Rzi, Mod::Rmi, Mod::Rpi};
  switch (mods.first_of(kModes)) {
    case Mod::Rni: return Rounding::Nearest;
    case Mod::Rzi: return Rounding::Zero;
    case Mod::Rmi: return Rounding::Down;
    case Mod::Rpi: return Rounding::Up;
    default: return Rounding::None;
  }
}

Compare Inst::compare() const {
  static constexpr Mod kOps[] = {Mod::Eq, Mod::Ne, Mod::Lt, Mod::Le, Mod::Gt, Mod::Ge, Mod::Lo, Mod::Ls, Mod::Hi, Mod::Hs,
                                 Mod::Equ, Mod::Neu, Mod::Ltu, Mod::Leu, Mod::Gtu, Mod::Geu, Mod::Num, Mod::Nan};
  switch (mods.first_of(kOps)) {
    case Mod::Ne: return Compare::Ne;
    case Mod::Lt: case Mod::Lo: return Compare::Lt;   // lo, ls, hi, hs: old spellings for unsigned types
    case Mod::Le: case Mod::Ls: return Compare::Le;
    case Mod::Gt: case Mod::Hi: return Compare::Gt;
    case Mod::Ge: case Mod::Hs: return Compare::Ge;
    case Mod::Equ: return Compare::Equ;
    case Mod::Neu: return Compare::Neu;
    case Mod::Ltu: return Compare::Ltu;
    case Mod::Leu: return Compare::Leu;
    case Mod::Gtu: return Compare::Gtu;
    case Mod::Geu: return Compare::Geu;
    case Mod::Num: return Compare::Num;
    case Mod::Nan: return Compare::Nan;
    default: return Compare::Eq;
  }
}

Combine Inst::combine() const {
  return has(Mod::And) ? Combine::And : has(Mod::Or) ? Combine::Or : has(Mod::Xor) ? Combine::Xor : Combine::None;
}

Space Inst::space() const {
  if (has(Mod::Const)) return Space::Const;
  if (has(Mod::Global)) return Space::Global;
  if (has(Mod::Local)) return Space::Local;
  if (has(Mod::Shared)) return Space::Shared;
  if (has(Mod::Param) || has(Mod::ParamEntry) || has(Mod::ParamFunc)) return Space::Param;
  return Space::Generic;
}

AtomicOp Inst::atomic() const {
  static constexpr Mod kOps[] = {Mod::And, Mod::Or, Mod::Xor, Mod::Add, Mod::Inc, Mod::Dec, Mod::Min, Mod::Max, Mod::Exch, Mod::Cas};
  switch (mods.first_of(kOps)) {
    case Mod::And: return AtomicOp::And;
    case Mod::Or: return AtomicOp::Or;
    case Mod::Xor: return AtomicOp::Xor;
    case Mod::Inc: return AtomicOp::Inc;
    case Mod::Dec: return AtomicOp::Dec;
    case Mod::Min: return AtomicOp::Min;
    case Mod::Max: return AtomicOp::Max;
    case Mod::Exch: return AtomicOp::Exchange;
    case Mod::Cas: return AtomicOp::CompareSwap;
    default: return AtomicOp::Add;
  }
}

Order Inst::order() const {
  if (has(Mod::Sc)) return Order::SequentiallyConsistent;
  if (has(Mod::AcqRel)) return Order::AcquireRelease;
  if (has(Mod::Acquire)) return Order::Acquire;
  if (has(Mod::Release)) return Order::Release;
  return Order::Relaxed;
}

bool Inst::block_scope() const { return has(Mod::ScopeCta); }

bool Inst::writes_dest() const { return op == Op::Bar ? has(Mod::Reduce) : opcode_info(op).has_dest; }

Type source_type(const Inst& inst, size_t i) {
  const Type t = inst.type, t2 = inst.type2;
  const size_t last = inst.ops.size() - 1;
  switch (inst.op) {
    case Op::Shl: case Op::Shr: return i == 2 ? Type::U32 : t;
    case Op::Shf: return i == 3 ? Type::U32 : t;
    case Op::Bfe: return i >= 2 ? Type::U32 : t;
    case Op::Bfi: return i >= 3 ? Type::U32 : t;
    case Op::Szext: return i == 2 ? Type::U32 : t;
    case Op::Fns: return i == 3 ? Type::S32 : Type::U32;
    case Op::Mad: return i == 3 && inst.has(Mod::Wide) ? wide_type(t) : t;
    case Op::Dp4a: case Op::Dp2a: return i == 3 ? dest_type(inst) : Type::B32;
    case Op::Add: case Op::Sub: return i == 1 && t2 != Type::None ? t2 : t;
    case Op::Fma: return i <= 2 && t2 != Type::None ? t2 : t;
    case Op::Set: return i == 3 ? Type::Pred : t2;
    case Op::Setp: case Op::Selp: return i == 3 ? Type::Pred : t;
    case Op::Slct: return i == 3 ? t2 : t;
    case Op::Lop3: return i == 5 ? Type::Pred : Type::B32;
    case Op::Cvt: return t2;
    case Op::Isspacep: return Type::U64;
    case Op::Brx: return i == 0 ? Type::U32 : Type::None;
    case Op::Bar: return i == last && inst.has(Mod::Reduce) ? Type::Pred : Type::U32;
    case Op::BarWarpSync: return Type::U32;
    case Op::Vote: return i == 1 ? Type::Pred : Type::U32;
    case Op::Match: case Op::Redux: return i == 1 ? t : Type::U32;
    case Op::Shfl: case Op::Video: return Type::B32;
    case Op::Ld: case Op::Bra: case Op::Call: return Type::None;
    case Op::St: case Op::Red: return i == 0 ? Type::None : t;
    case Op::Atom: return i == 1 ? Type::None : t;
    default: return t;
  }
}

Type dest_type(const Inst& inst) {
  switch (inst.op) {
    case Op::Setp: case Op::Testp: case Op::Isspacep: return Type::Pred;
    case Op::Popc: case Op::Clz: case Op::Bfind: case Op::Match: return Type::U32;
    case Op::Mul: case Op::Mad: return inst.has(Mod::Wide) ? wide_type(inst.type) : inst.type;
    case Op::Dp4a: case Op::Dp2a: return inst.type == Type::U32 && inst.type2 == Type::U32 ? Type::U32 : Type::S32;
    case Op::Video: return Type::B32;
    default: return inst.type;
  }
}

uint64_t function_token(std::string_view name) {
  return 0x6757ull << 48 | hash_bytes(name.data(), name.size()) >> 16;
}

bool compatible(const Prototype& a, const Function& f) {
  const auto same = [](const std::vector<Formal>& x, const std::vector<Formal>& y) {
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); i++) if (x[i].size != y[i].size) return false;
    return true;
  };
  return same(a.rets, f.rets) && same(a.params, f.params);
}

}  // namespace gw::ptx
