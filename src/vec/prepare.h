// prepare.h - the scalar side of both back ends: a canonical kernel in, a kernel that is specialised, cleaned up and ready for a tile out. Private to vec.
#pragma once
#include "jit/backend.h"
#include "vec/tile.h"

namespace gw::vec {

struct PrepareOptions {
  bool vectorise = true;     // false: only what the scalar back end needs. No loop transformation, position calls stay as they are
  bool fold_grid = true;     // express positions as global ids where possible (never done for kernels that are not free iteration spaces)
  int unroll_budget = 0;     // > 0: unroll loops with constant trip counts fully while the kernel stays below this many instructions (whole-block tiles)
  int strip = 0;             // > 0: gw.vec.strip after every so many iterations of loops that all threads of the launch run equally often. Only with Space::Grid
  bool split_rows = false;   // split_linear_index(). Only with Space::Grid
  bool clip = true;          // leave guards around the whole kernel to the loops around the tiles (guards.h). Only with Space::Grid
};

// Result of prepare().
//   - Every position function is called at most once, in the entry block. If `grid_space`, the only ones left are gw.vec.gid.* and the constants of the launch.
//   - Barriers and strips are the last instruction before an unconditional branch.
//   - No aggregate or vector value lives longer than one block; extractvalue follows the instruction that makes the aggregate.
//   - One return, in a block of its own, no switch, no unreachable. Reducible, LoopSimplify and LCSSA form (finish_cfg()).
struct PreparedKernel {
  llvm::Function* f = nullptr;
  bool grid_space = false;
  bool split_rows = false;             // the global ids x and y are column and row of the linear index that the launch calls x
  bool has_barrier = false;
  bool has_strips = false;
  bool has_warp_ops = false;           // operations between the lanes of a warp
  bool has_fp = false;                 // MXCSR matters
  bool uses_dynamic_shared = false;    // gw.dynshared or gw.sharedsize: the size of shared memory is not static_shared
  std::vector<jit::Guard> guards;      // of spec.guards: those the code relies on
};

PreparedKernel prepare(llvm::Function& f, const KernelInfo& info, const jit::CompileSpec& spec, const PrepareOptions& options, PassRunner& passes);

// LLVM 18 crashes (X86InstrInfo::unfoldMemoryOperand, called by "Early Machine Loop Invariant Code Motion") when an instruction in a loop has a broadcast
// half-precision constant as memory operand. Constants that come out of an empty piece of assembly are not folded into instructions.
void hide_half_constants(llvm::Function& f);

// Reducible, a block with nothing but the return, single latch, dedicated exits, LCSSA. Needed again after every change of the CFG.
void finish_cfg(llvm::Function& f, PassRunner& passes);

// Replaces the private arrays of a prepared kernel by addresses in the private memory of a tile of `threads` threads. Returns its size in bytes.
// Arrays whose accesses all have one size and whose address does not escape are interleaved: element i of all threads side by side.
uint64_t lay_out_private_memory(llvm::Function& f, int threads);

// True if the value is the same for all threads of the launch and can be recomputed anywhere: parameters, constants and arithmetic on them.
bool launch_invariant(const llvm::Value* v);
// Can a thread load something from global memory that it has stored? KernelSummary::reads_own_writes does not know about guards: this looks at what apply_guards()
// has noted on the accesses of a prepared kernel, and not at their order.
bool may_read_own_stores(const llvm::Function& f);
// Recomputes such a value at `b`, in another function. `launch` and `params` are its GwLaunch* and parameter block.
llvm::Value* rebuild_invariant(Builder& b, llvm::Value* v, llvm::Value* launch, llvm::Value* params);
// Loads what a position function that is constant during a launch returns (ntid, nctaid, dynshared, sharedsize, gridid, nwarpid). Null for the others.
llvm::Value* load_launch_constant(Builder& b, ir::IntrInfo what, llvm::Value* launch);

}  // namespace gw::vec
