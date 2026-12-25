// stencil.h - what a thread of a kernel computes, as a formula over the cells around it. Private to time tiling.
//
// read_stencil() follows one symbolic thread through the kernel IR, with the launch's integers and pointers as numbers and its floats as names. Integers are
// linear in the position of the thread, so every branch that is the same for all threads of the box can be decided, and loops with constant bounds unroll
// themselves. Whatever cannot be followed exactly is refused.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "base/status.h"
#include "base/types.h"
#include "timetile/row_code.h"

namespace llvm { class Function; }

namespace gw::timetile {

struct StencilNode {
  enum Op : uint8_t {
    Cell,                            // the input at (dx, dy) from the thread's own cell
    Source,                          // the thread's own cell of Stencil::sources[slot]
    Uniform,                         // a float parameter: the value of KernelInfo::slots[slot]
    Constant,                        // bits
    Add, Sub, Mul, Div, Neg, Fma, Abs, Sqrt,
    Min, Max,                        // PTX rules: a NaN loses, -0 < +0
    Select,                          // arg[0] <predicate> arg[1] ? arg[2] : arg[3]
  };
  Op op = Constant;
  uint8_t predicate = 0;             // llvm::CmpInst::Predicate
  int16_t dx = 0, dy = 0;
  uint32_t slot = 0, bits = 0;
  int32_t arg[4] = {-1, -1, -1, -1};
  bool operator==(const StencilNode&) const = default;
};

// Where a two-dimensional array of floats lies: the cell of thread (x, y) starts at origin + 4 x + pitch y.
struct Cells {
  int64_t origin = 0, pitch = 0;     // bytes
  bool operator==(const Cells&) const = default;
};

// out(x, y) = nodes.back(), in fp32, rounding to nearest.
struct Stencil {
  std::vector<StencilNode> nodes;    // operands come before their users; all are used
  int radius = 0;                    // largest |dx| or |dy|
  std::vector<Cells> sources;        // arrays that no launch writes: right-hand sides, coefficients per cell. At most kMaxSources; one read at two offsets counts twice
  std::string key() const;           // equal for equal formulas, wherever the arrays are
};

// Offsets in the parameter block of two pointers.
struct SwappedPointers {
  static constexpr uint32_t kNone = ~0u;
  uint32_t offset[2] = {kNone, kNone};
  bool any() const { return offset[0] != kNone; }
};

// The formula of `launch` and of all launches that differ from it only in that the pointers at `swapped`, if there are any, change places.
// f is canonical. Every thread of `inside` must write exactly its cell of `out`, and read nothing but cells of `in` near its own and source arrays. Whether the source
// arrays are apart from what is written is for the caller to check.
Expected<Stencil> read_stencil(const llvm::Function& f, const KernelInfo& info, const GwLaunch& launch, const Box3& inside, Cells in, Cells out, SwappedPointers swapped);

}  // namespace gw::timetile
