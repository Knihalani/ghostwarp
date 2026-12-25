// evaluate.h - from kernel IR and the numbers of a launch to what the launch does to memory. Private to lift.
//
// prepare() copies a kernel and brings the copy into the shape the evaluator wants. evaluate() then walks the control-flow graph once, with symbolic thread ids,
// and returns the effects of the launch: "for all threads and all values of these counters, the cell at this address becomes this function of the memory before
// the launch". Loops are closed, never executed, so the time does not depend on the size of the launch.
//
// evaluate() refuses whatever it does not understand completely. What it returns holds for the launch under these assumptions, which the matchers (common.cpp)
// and bindable() check afterwards:
//   - no thread reads a cell that another thread writes (check_memory);
//   - buffers that are written do not overlap any other buffer (bindable, on the actual pointers).
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "lift/expression.h"

namespace llvm {
class Function;
class Module;
}  // namespace llvm

namespace gw::lift {

// One dimension of the set of iterations that perform an effect, besides the threads: 0 <= counter < T.
struct Dim {
  int counter;
  Poly T;
};
struct Effect {
  enum Kind : uint8_t { Set, Atomic } kind = Set;
  int base = 0;                   // symbol of the buffer
  Poly addr;                      // byte offset from it
  Ty ty = Ty::I32;
  E val = nullptr;                // Set: the new content. Atomic: the operand
  std::vector<Dim> loops;         // outermost first
  E pred = nullptr;               // happens only if this holds
  int phase = 0;                  // number of barriers before it
  int seq = 0;                    // program order
  StepOp op = StepOp::IAdd;       // of an Atomic
};

struct Summary {
  std::unique_ptr<Context> ctx;   // owns every expression below
  std::vector<Effect> effects;    // on device memory, in program order
  int gid[3] = {};                // symbols of the global thread ids
  int64_t extent[3] = {};         // number of threads per axis
  bool ok = false;
  std::string why;                // the reason for a refusal
};

inline constexpr uint64_t kLowestAddress = 4096, kHighestAddress = uint64_t(1) << 47;

// A module of its own (in the same LLVMContext) with a copy of the kernel, canonicalised for evaluate(). Null if the kernel refers to something that cannot be
// copied. The original is not touched.
std::unique_ptr<llvm::Module> prepare(const llvm::Function& kernel);
// `kernel`: the one definition in the module that prepare() returned. The symbol of a buffer has the number of its pointer slot as axis. `slots`: values of
// KernelInfo::slots. Of a pointer slot only matters whether it holds an address at all: the result is valid for all pointers in [kLowestAddress, kHighestAddress).
// Never throws.
Summary evaluate(llvm::Function& kernel, const KernelInfo& info, const GwLaunch& launch, const uint64_t* slots);
std::string to_string(const Summary&);

}  // namespace gw::lift
