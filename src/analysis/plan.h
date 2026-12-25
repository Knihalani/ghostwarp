// plan.h - what bind() compiles a footprint into: flat tables that concretise() walks without branches on tree shapes. Private to module analysis.
//
// Everything is cut into two kinds of things:
//   values    the same for all threads of the launch: constants, slots, and what is computed from them by a short straight-line program
//   linears   value + sum of value * id + sum of value * variable, where ids are the coordinates of a thread and variables are bounded: loop counters and
//             every part of an address that is not linear in the ids (n/3, min(i, n-1), i % 8). Only the interval of a variable matters
// Guards are applied first. They shrink a box of threads; everything else is then evaluated for the threads that are left.
#pragma once
#include <vector>

#include "analysis/footprint.h"

namespace gw::analysis {

using Ref = uint16_t;                // index of a value

// Coordinates of a thread: its global id, its position in the block, its block; three axes each.
enum : int { kIdGid = 0, kIdTid = 3, kIdBlock = 6, kIds = 9 };

struct ValueOp {
  enum Code : uint8_t { SlotZext, SlotSext /* imm: slot */, Grid /* imm: axis */, AddScaled /* a + b * imm */, Product /* a * b */, SExt, ZExt, SMax, SMin, UMax, UMin, UDiv, SDiv };
  Code code;
  uint8_t bits = 64;                 // of a slot or a cast
  Ref dst = 0, a = 0, b = 0;
  int64_t imm = 0;
};

struct Coef { Ref value; uint16_t of; };                       // of: an id or a variable
struct Linear { uint32_t first = 0; uint16_t ids = 0, vars = 0; Ref constant = 0; };  // coefs[first ...]: first those of ids, then those of variables

struct Variable {
  enum Kind : uint8_t { Counter /* 0..a */, Range /* lo..hi */, Unbounded, Product, Quotient, Remainder /* a op b */, MinMax, Cast };
  Kind kind;
  Expr::Kind op = Expr::Unknown;     // which division, minimum or cast
  uint8_t bits = 64;
  bool even = false;                 // Counter: runs equally far in every thread
  uint16_t a = 0, b = 0;             // linears
  int64_t lo = 0, hi = 0;
};
struct Check { uint16_t linear; Expr::Kind cast; uint8_t bits; };  // the linear must fit the narrow type, else the addresses that use it are unknown

struct Condition {
  enum Kind : uint8_t {
    Atom,                            // linear >= 0
    And, Or,                         // of the `count` conditions whose indices start at children[first]
    Unsigned,                        // an unsigned comparison of (linear mod 2^bits) with `limit`: children[first] says the same without the modulus, which is
                                     // right as long as linear is in (limit - 2^bits, 2^bits). Otherwise: maybe
    Fits,                            // children[first] if linear fits `bits` bits, else maybe
    Maybe,
  };
  Kind kind;
  uint8_t bits = 0;
  bool is_signed = false;            // Fits
  uint16_t linear = 0, limit = 0;
  uint32_t first = 0, count = 0;
};
struct Guard {
  int32_t condition = -1;            // root condition, -1: none
  uint32_t early_begin = 0, early_end = 0;  // variables of the condition, evaluated for all threads
  uint32_t late_begin = 0, late_end = 0;    // variables of the addresses, evaluated for the threads that passed
  uint32_t check_begin = 0, check_end = 0;
};

struct PlannedAccess {
  uint16_t linear = 0, guard = 0, root = 0;
  uint8_t op = 0;
  Mode mode = Mode::Read;
  bool commutes = false;
  bool whole_loops = false;          // all variables are even counters of different loops: the access may be exact
  uint32_t width = 4;
  uint64_t checks = 0;               // bit i: depends on check i of the guard; bit 63 stands for all from 63 on
};
struct Root { int32_t slot = -1, global = -1; };

struct Program {
  bool valid = false;                // false: too large or malformed; the footprint is then unknown
  bool uses_split_ids = false;       // some linear uses tid or ctaid
  std::vector<int64_t> values;       // initial contents: the constants, 0 where an op stores its result
  std::vector<ValueOp> ops;
  std::vector<Coef> coefs;
  std::vector<Linear> linears;
  std::vector<Variable> variables;
  std::vector<uint32_t> children;
  std::vector<Condition> conditions;
  std::vector<Check> checks;
  std::vector<Guard> guards;
  std::vector<PlannedAccess> accesses;
  std::vector<Root> roots;

  // The slots that `values` depend on: launches that agree in them, and in the grid, differ in the addresses of the roots only.
  static constexpr uint32_t kMaxKeys = 8;
  uint32_t nkeys = 0;                // kMaxKeys + 1: too many to compare
  uint16_t keys[kMaxKeys] = {};
};
// Limits that keep the state of an evaluation on the stack.
inline constexpr size_t kMaxValues = 1024, kMaxVariables = 512, kMaxGuards = 128, kMaxRoots = 128, kMaxAccesses = 512;

struct CostOp { enum Code : uint8_t { Const, Slot, Grid, Add, Mul, Max, Min, Div, Low } code; uint8_t bits = 64; bool is_signed = false; uint32_t index = 0; double imm = 0; };
inline constexpr size_t kMaxCostStack = 32;

struct ConstRead { uint32_t global; uint32_t lo, hi; };        // bytes of Const slots, relative to the variable

struct FootprintPlan {
  uint64_t id = 0;                   // never reused, so that results can be remembered for a plan that may be gone. 0 is no plan
  bool known = false;
  bool never_free = false;           // may_spin kernels, host-visible effects
  Dim3 grid, block;                  // components of grid that are 0 are read from the launch
  Program all, writes;               // all accesses; only those that write, for write_hulls()
  std::vector<ConstRead> const_reads;
  std::vector<CostOp> cost;          // postfix; empty: unknown
};

Program compile_accesses(const std::vector<const Access*>& accesses, const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared);

}  // namespace gw::analysis
