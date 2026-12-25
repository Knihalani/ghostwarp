// opcodes.h - the PTX instruction inventory: which opcodes, qualifiers and types this front end understands.
//
// Everything the parser accepts as a known instruction is described by one row of the table in opcodes.cpp. An instruction that
// does not match its row (a qualifier or a type the row does not list) becomes Op::Unsupported and is reported, with its text and
// its line, when a kernel reaches it. A qualifier is therefore never dropped silently.
#pragma once
#include <cstdint>
#include <string_view>

#include "ptx/types.h"

namespace gw::ptx {

enum class Op : uint8_t {
  Unsupported,
  // integer
  Add, Sub, Mul, Mad, Mul24, Mad24, Sad, Div, Rem, Abs, Neg, Min, Max, Popc, Clz, Bfind, Fns, Brev, Bfe, Bfi, Bmsk, Szext,
  Dp4a, Dp2a, Clmad, Addc, Subc, Madc,
  // floating point (the ones above also exist for floating-point types)
  Testp, Copysign, Fma, Rcp, Sqrt, Rsqrt, Sin, Cos, Lg2, Ex2, Tanh,
  // comparison and selection
  Set, Setp, Selp, Slct,
  // logic and shifts
  And, Or, Xor, Not, Cnot, Lop3, Shf, Shl, Shr, Prmt,
  // data movement
  Mov, Ld, St, Hint, Isspacep, Cvta, Cvt,
  // control flow
  Bra, Brx, Call, Ret, Exit,
  // synchronisation and communication
  Bar, BarWarpSync, Fence, Membar, Atom, Red, Shfl, Vote, Match, Activemask, Redux,
  // stack
  StackSave, StackRestore, Alloca,
  // miscellaneous
  Trap,
  // video
  Vadd, Vsub, Vabsdiff, Vmin, Vmax, Vshl, Vshr, Vmad, Vset,
};

// Qualifiers other than types. One enumerator per spelling, whatever it means in a given instruction.
enum class Mod : uint8_t {
  // rounding
  Rn, Rna, Rz, Rm, Rp, Rni, Rzi, Rmi, Rpi,
  // arithmetic
  Ftz, Noftz, Sat, Cc, NaN, Lo, Hi, Wide, Approx, Full, Xorsign, Abs, Relu, Pzo, Satfinite,
  // comparison
  Eq, Ne, Lt, Le, Gt, Ge, Ls, Hs, Equ, Neu, Ltu, Leu, Gtu, Geu, Num, Nan,
  // combining and atomic operations
  And, Or, Xor, Add, Inc, Dec, Min, Max, Exch, Cas, Popc,
  // testp
  Finite, Infinite, Number, Notanumber, Normal, Subnormal,
  // bit fields and shifts
  Shiftamt, Left, Right, Clamp, Wrap, F4e, B4e, Rc8, Ecl, Ecr, Rc16,
  // synchronisation
  Sync, Arrive, Reduce, Up, Down, Bfly, Idx, All, Any, Uni, Ballot,
  // memory order and scope
  Weak, Volatile, Relaxed, Acquire, Release, AcqRel, Sc, ScopeCta, ScopeCluster, ScopeGpu, ScopeSys, ScopeGl,
  // state spaces
  Const, Global, Local, Param, ParamEntry, ParamFunc, Shared,
  // vectors
  V2, V4, V8,
  // cvta
  To,
  // video: selectors live on the operands
  // hints without meaning for a CPU: cache operators, eviction priorities, .aligned, .nc, .unified
  Hint, Nc, Aligned,
  Count,
};

class ModSet {
 public:
  constexpr ModSet() = default;
  constexpr bool has(Mod m) const { return words_[index(m)] >> shift(m) & 1; }
  constexpr void add(Mod m) { words_[index(m)] |= 1ull << shift(m); }
  constexpr bool subset_of(const ModSet& o) const { return !(words_[0] & ~o.words_[0]) && !(words_[1] & ~o.words_[1]); }
  // The first of the listed qualifiers that is present, or `otherwise`.
  template <size_t N> constexpr Mod first_of(const Mod (&list)[N], Mod otherwise = Mod::Count) const {
    for (Mod m : list) if (has(m)) return m;
    return otherwise;
  }

 private:
  static constexpr int index(Mod m) { return int(m) / 64; }
  static constexpr int shift(Mod m) { return int(m) % 64; }
  uint64_t words_[2] = {0, 0};
};
static_assert(int(Mod::Count) <= 128);

// One set bit per Type.
using TypeSet = uint32_t;
constexpr TypeSet type_bit(Type t) { return 1u << int(t); }
static_assert(kTypeCount <= 32);

struct OpInfo {
  std::string_view name;             // the first word: "add", "bar", ...
  Op op = Op::Unsupported;
  uint8_t min_operands = 0, max_operands = 0;
  ModSet mods;                       // accepted qualifiers
  TypeSet types = 0, types2 = 0;     // accepted first and second type; 0 = none expected
  bool has_dest = false;             // operand 0 is written
};

// nullptr if the opcode is unknown.
const OpInfo* find_opcode(std::string_view name);
const OpInfo& opcode_info(Op op);

// The part of an opcode after a dot. Returns false if it is not a known qualifier (or type).
bool find_mod(std::string_view text, Mod* out);
Type find_type(std::string_view text);  // Type::None if it is not a type

}  // namespace gw::ptx
