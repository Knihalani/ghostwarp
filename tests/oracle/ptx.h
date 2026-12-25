// ptx.h - what the reference interpreter knows about a PTX module after parsing.
//
// gwref is written from the PTX ISA manual and shares nothing with the engine: no file below src/ or include/ may be included here.
#pragma once
#include <bitset>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gwref {

// The program or the specification cannot be run: syntax, unknown instruction, unknown name.
struct Error : std::runtime_error {
  using std::runtime_error::runtime_error;
};
// The program itself did something wrong while running: bad address, trap, assertion, deadlock, undefined shuffle.
struct Fault : Error {
  using Error::Error;
};

enum class TypeClass : uint8_t { Bits, Unsigned, Signed, Float, Predicate };

struct Type {
  TypeClass cls = TypeClass::Bits;
  uint8_t bits = 32;    // of one lane
  uint8_t lanes = 1;    // 2 for u16x2, f16x2 ...
  bool brain = false;   // bf16
  bool is_float() const { return cls == TypeClass::Float; }
  bool is_signed() const { return cls == TypeClass::Signed; }
  bool is_predicate() const { return cls == TypeClass::Predicate; }
  unsigned width() const { return unsigned(bits) * lanes; }
  unsigned bytes() const { return is_predicate() ? 1 : width() / 8; }
  Type lane() const { return {cls, bits, 1, brain}; }
};
inline constexpr Type kU32{TypeClass::Unsigned, 32}, kU64{TypeClass::Unsigned, 64}, kPred{TypeClass::Predicate, 1};

bool parse_type(std::string_view name, Type* out);

enum class Space : uint8_t { Generic, Global, Shared, Local, Const, Param };

enum class Opcode : uint8_t {
  Abs, ActiveMask, Add, Addc, And, Atom, Bar, Bfe, Bfi, Bfind, Bmsk, Bra, Brev, Brx, Call, Clz, Cnot, Copysign, Cos, Cvt, Cvta, Div, Dp2a, Dp4a,
  Ex2, Exit, Fence, Fma, Fns, Isspacep, Ld, Lg2, Lop3, Mad, Mad24, Madc, Match, Max, Min, Mov, Mul, Mul24, Neg, Nop, Not, Or, Popc, Prmt, Rcp,
  Red, Redux, Rem, Ret, Rsqrt, Sad, Selp, Set, Setp, Shf, Shfl, Shl, Shr, Sin, Slct, Sqrt, St, Sub, Subc, Szext, Tanh, Testp, Trap, Vote, Xor
};

// Everything between the dots that is not a type, a state space, a rounding mode or a vector size.
enum class Mod : uint8_t {
  Ftz, Sat, Approx, Full, Wide, Hi, Lo, Cc, Clamp, Wrap, Sync, Uni, Abs, XorSign, NaN, ShiftAmt, To, Idx,  // general
  Eq, Ne, Lt, Le, Gt, Ge, Ls, Hs, Equ, Neu, Ltu, Leu, Gtu, Geu, Num, IsNan,                                // comparisons (.lo and .hi are above)
  And, Or, Xor, Add, Min, Max, Inc, Dec, Exch, Cas,                                                        // atomics, reductions, setp
  All, Any, Ballot, Up, Down, Bfly, Popc, Warp, Red,                                                       // warp operations, barriers
  F4e, B4e, Rc8, Ecl, Ecr, Rc16,                                                                           // prmt
  Finite, Infinite, Number, NotANumber, Normal, Subnormal,                                                 // testp
  Memory,                                                                                                  // .volatile .relaxed .acquire .sys ...: no effect here
  Count
};
using Mods = std::bitset<size_t(Mod::Count)>;

enum class Rounding : uint8_t { Nearest, Zero, Down, Up };

enum class SpecialReg : uint8_t {
  Tid, Ntid, Ctaid, Nctaid, LaneId, WarpId, NWarpId, GridId, MaskEq, MaskLt, MaskLe, MaskGt, MaskGe, Clock, SmId, NSmId
};

struct Operand {
  enum class Kind : uint8_t { None, Register, Immediate, Float32, Float64, Special, Symbol, Address, List };
  Kind kind = Kind::None;
  bool negated = false;       // !%p1
  int reg = -1;               // Register, and the base register of an Address
  int second_reg = -1;        // the q of  %p|%q
  uint64_t value = 0;         // bits of an immediate
  int64_t offset = 0;         // Symbol and Address: byte offset from the base, the variable's own offset or address included
  SpecialReg special = SpecialReg::Tid;
  uint8_t axis = 0;
  bool resolved = false;      // Symbol and Address: `name` was found and `space` is valid
  Space space = Space::Generic;
  std::string name;
  std::vector<Operand> list;  // {a, b}  and  (a, b)
};

struct Function;

struct Instruction {
  Opcode op = Opcode::Nop;
  int line = 0;
  std::string text;             // as written, without operands: "ld.global.v2.f32"
  int guard = -1;               // @%p
  bool guard_negated = false;   // @!%p
  std::vector<Operand> args;
  Type type, type2;             // first and second type of the mnemonic; equal if there is only one
  Space space = Space::Generic;
  Mods mods;
  Rounding rounding = Rounding::Nearest;
  bool to_integer = false;      // .rni .rzi .rmi .rpi, direction in `rounding`
  uint8_t vector = 1;           // .v2 .v4
  int target = -1;              // bra
  std::vector<int> targets;     // brx.idx
  Function* callee = nullptr;   // direct call
  mutable uint64_t count = 0;   // how often it was executed
  bool has(Mod m) const { return mods[size_t(m)]; }
};

struct Variable {
  std::string name;
  Space space = Space::Global;
  uint64_t offset = 0;          // shared, local, param: from the start of the segment
  uint64_t bytes = 0;
  unsigned align = 1;
  bool unsized = false;         // extern shared memory: placed behind all other shared variables
  uint8_t* storage = nullptr;   // global, const
  int reg = -1;                 // a function parameter or result that is passed in a register, of type `type`
  Type type;
};

struct Function {
  std::string name;
  bool is_kernel = false;
  bool is_declaration = false;
  std::vector<Variable> params;
  bool returns_value = false;
  Variable result;
  size_t registers = 0;
  uint64_t local_bytes = 0;
  uint64_t param_bytes = 0;     // of the whole .param segment: result, parameters, argument slots of calls
  uint64_t signature_bytes = 0; // result and parameters only: for a kernel, the size of its parameter block
  std::vector<Instruction> body;
};

struct Module {
  std::unordered_map<std::string, std::unique_ptr<Function>> functions;
  std::vector<Function*> function_table;                 // function pointers are indices into this table
  std::unordered_map<std::string, Variable> variables;   // module scope
  std::vector<std::unique_ptr<uint8_t[]>> storage;
  uint64_t shared_bytes = 0;                             // of all .shared variables; dynamic shared memory follows, 16-byte aligned

  static Module parse(const std::string& ptx);
  Function* find_kernel(const std::string& name) const;
};

// Values of generic pointers. Global memory uses the host's own addresses, which are below 2^56.
inline constexpr uint64_t kWindowMask = 0xff00000000000000ull;
inline constexpr uint64_t kSharedWindow = 0x0200000000000000ull;
inline constexpr uint64_t kLocalWindow = 0x0300000000000000ull;
inline constexpr uint64_t kFunctionWindow = 0x0400000000000000ull;  // | (index + 1) << 4
inline constexpr uint64_t kParamWindow = 0x0500000000000000ull;

}  // namespace gwref
