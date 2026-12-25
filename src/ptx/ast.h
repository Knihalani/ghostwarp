// ast.h - parsed and linked PTX. Private to src/ptx and src/interp.
//
// Shape: an Ast owns variables and functions; a Function owns its registers, its own variables and one flat list of instructions.
// Operands point straight at variables, functions and instruction indices, so consumers never look anything up by name.
// Linking does not rewrite operands: a declaration (or a weak duplicate) points to the symbol that replaces it, and everybody
// goes through resolve().
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ptx/opcodes.h"
#include "ptx/types.h"
#include "ptx/video.h"

namespace gw::ptx {

struct Function;

struct Symbol {
  std::string name;                  // unique in the program after linking
  bool is_extern = false;            // .extern, or a function without a body
  bool is_weak = false;              // .weak or .common: duplicates collapse
  bool is_visible = false;           // .visible, .extern, .weak or .common: known to the other texts
  uint32_t text = 0;                 // index of the text it came from
  uint32_t line = 0;
};

struct Variable : Symbol {
  Space space = Space::Global;
  Type type = Type::None;            // of an element; None for textures, samplers and surfaces
  uint32_t align = 1;
  uint64_t size = 0;                 // bytes
  uint32_t stride = 0;               // bytes per element of the outermost dimension: a[i] is at i * stride
  bool is_array = false;
  bool is_unsized = false;           // declared with []: dynamic shared memory, extern arrays
  bool is_managed = false;
  bool is_pointer = false;           // parameters: carries .ptr
  std::vector<char> init;            // see GlobalVar::init
  struct Reloc {
    uint64_t offset;
    const Variable* variable;        // exactly one of the two is set
    const Function* function;
    int64_t addend;
  };
  std::vector<Reloc> relocs;
  const Variable* definition = nullptr;  // set by the linker if another variable replaces this one
};

enum class SpecialKind : uint8_t {
  Tid, Ntid, Ctaid, Nctaid,          // with an axis
  LaneId, WarpId, NWarpId, GridId,
  LanemaskEq, LanemaskLe, LanemaskLt, LanemaskGe, LanemaskGt,
  Clock, ClockHi, Clock64, GlobalTimer, GlobalTimerLo, GlobalTimerHi,
  TotalShared, DynamicShared,        // %total_smem_size, %dynamic_smem_size
  Constant,                          // registers with a fixed value here: %smid, %nsmid, %envreg3, %pm0
};
struct Special {
  SpecialKind kind = SpecialKind::Constant;
  uint8_t axis = 0;
  Type type = Type::U32;
  uint32_t value = 0;                // of a Constant
};

struct Operand {
  enum class Kind : uint8_t {
    None,                            // `_`, a result nobody wants
    Reg,                             // reg; `negated` for !p
    Int,                             // imm
    Float32, Float64,                // imm holds the bits
    Special,
    VarAddress,                      // the address of `var` + imm
    FuncAddress,
    Memory,                          // [ base + imm ], base a register, a variable (+ reg * scale), or nothing
    Vector,                          // { a, b, ... } or the elements of a vector register
    Label,                           // imm = index of the target instruction
    Table,                           // imm = index into Function::branch_tables
    Prototype,                       // imm = index into Function::prototypes
  };
  Kind kind = Kind::None;
  bool negated = false;
  Special special;
  int32_t reg = -1;                  // Reg and Memory
  uint32_t scale = 1;                // Memory: factor of `reg` when indexing an array variable
  int64_t imm = 0;
  const Variable* var = nullptr;
  const Function* func = nullptr;
  std::vector<Operand> elems;

  bool is(Kind k) const { return kind == k; }
};

enum class Compare : uint8_t { Eq, Ne, Lt, Le, Gt, Ge, Equ, Neu, Ltu, Leu, Gtu, Geu, Num, Nan };
enum class Combine : uint8_t { None, And, Or, Xor };
enum class Rounding : uint8_t { None, Nearest, NearestAway, Zero, Down, Up };
enum class AtomicOp : uint8_t { And, Or, Xor, Add, Inc, Dec, Min, Max, Exchange, CompareSwap };
enum class Order : uint8_t { Relaxed, Acquire, Release, AcquireRelease, SequentiallyConsistent };

struct Inst {
  Op op = Op::Unsupported;
  uint8_t vec = 1;                   // .v2 .v4 .v8
  Type type = Type::None, type2 = Type::None;
  Type type3 = Type::None;           // only of video instructions
  bool guard_negated = false;
  int32_t guard = -1;                // predicate register of @p, or -1
  int32_t dest2 = -1;                // q of `d|q`, or -1
  uint32_t line = 0;
  ModSet mods;
  std::vector<Operand> ops;          // operand 0 is the destination, if the opcode has one
  const Video* video = nullptr;      // of Op::Video, owned by the function
  std::string_view text;             // the instruction as written, for messages; points into Ast::texts

  bool has(Mod m) const { return mods.has(m); }
  Rounding rounding() const;         // of the floating-point result: rn, rna, rz, rm, rp
  Rounding integer_rounding() const; // rni, rzi, rmi, rpi
  Compare compare() const;
  Combine combine() const;           // and/or/xor of a comparison with another predicate
  Space space() const;               // Generic if none is written
  AtomicOp atomic() const;
  Order order() const;
  bool block_scope() const;          // .cta: only threads of the same block observe the order
  bool writes_dest() const;          // operand 0 is a register written by this instruction
};

// The type an instruction reads operand i with (i > 0 unless operand 0 is a source), and the type of its result. None for operands that are
// not values: labels, addresses, functions.
Type source_type(const Inst& inst, size_t i);
Type dest_type(const Inst& inst);

struct Formal {                      // a parameter or a return value
  Type type = Type::None;
  uint32_t size = 0, align = 1;
  Variable* var = nullptr;           // .param
  int32_t reg = -1;                  // .reg, the old style
};

struct Prototype {
  std::vector<Formal> rets, params;
};

struct Function : Symbol {
  bool is_entry = false;
  std::vector<Formal> rets, params;
  std::vector<Type> regs;
  std::vector<std::unique_ptr<Variable>> vars;  // .param, .local and .shared of this function
  std::vector<Inst> code;            // labels are indices; one past the end is a valid target and means `ret`
  std::vector<std::vector<uint32_t>> branch_tables;  // instruction indices
  std::vector<Prototype> prototypes; // .callprototype and .calltargets
  std::deque<Video> videos;          // Inst::video points here
  uint32_t max_block[3] = {0, 0, 0}, required_block[3] = {0, 0, 0};
  const Function* definition = nullptr;  // set by the linker
};

struct Ast {
  std::vector<std::unique_ptr<std::string>> texts;  // what Inst::text points into
  std::vector<std::unique_ptr<Variable>> vars;      // module scope, in file order
  std::vector<std::unique_ptr<Function>> functions; // in file order
  std::map<std::string, const Function*, std::less<>> by_name;  // definitions, plus externs nobody defines
  std::vector<const Function*> address_taken;       // definitions whose address the program uses as a value
  uint64_t hash = 0;

  const Function* find(std::string_view name) const {
    const auto it = by_name.find(name);
    return it == by_name.end() ? nullptr : it->second;
  }
};

inline const Variable& resolve(const Variable* v) {
  while (v->definition) v = v->definition;
  return *v;
}
inline const Function& resolve(const Function* f) {
  while (f->definition) f = f->definition;
  return *f;
}

uint64_t function_token(std::string_view name);

// Two lists of formals that can be passed for each other: same number, same sizes.
bool compatible(const Prototype& a, const Function& f);

}  // namespace gw::ptx
