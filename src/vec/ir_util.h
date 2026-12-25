// ir_util.h - small helpers for writing and transforming LLVM IR. Private to vec.
#pragma once
#include <llvm/ADT/STLFunctionalExtras.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/PassManager.h>

#include <functional>
#include <string>

#include "base/kernel_ir.h"

namespace llvm { class CallInst; class TargetMachine; }

namespace gw::vec {

// Thrown inside the module when a kernel is outside what a back end can do, caught in Backend::emit. Never leaves the module.
struct Unsupported { std::string why; };
[[noreturn]] inline void refuse(std::string why) { throw Unsupported{std::move(why)}; }

using Builder = llvm::IRBuilder<>;

// ---- structured control flow. The builder ends up behind the construct. State that changes inside lives in allocas.
void if_then(Builder& b, llvm::Value* cond, llvm::function_ref<void()> then);
void if_else(Builder& b, llvm::Value* cond, llvm::function_ref<void()> then, llvm::function_ref<void()> otherwise);
// for (i = lo; i < hi; i += step) body(i), signed compare. `lo`, `hi` and `step` have the same integer type.
void for_range(Builder& b, llvm::Value* lo, llvm::Value* hi, llvm::Value* step, const char* name, llvm::function_ref<void(llvm::Value*)> body);
// do body() while (the value it returns);
void do_while(Builder& b, const char* name, llvm::function_ref<llvm::Value*()> body);
// Alloca in the entry block of the function being built.
llvm::AllocaInst* entry_alloca(Builder& b, llvm::Type* type, const llvm::Twine& name, uint64_t align = 0);

// Loads that no store of the launch can change.
llvm::LoadInst* load_invariant(Builder& b, llvm::Type* type, llvm::Value* base, uint64_t offset, const llvm::Twine& name);

// PTX min and max of floating-point values: NaN loses, -0 < +0. Associative, so the order of a reduction does not matter. Scalars or vectors.
llvm::Value* fp_min_max(Builder& b, llvm::Value* x, llvm::Value* y, bool max);

// The value that does not change a warp reduction (gw.redux.<op>.<ty>).
llvm::Constant* neutral_element(ir::IntrInfo what, llvm::Type* t);

// ---- reading kernels
llvm::StringRef callee_name(const llvm::Instruction& i);  // empty if `i` is not a direct call
ir::IntrInfo intrinsic(const llvm::Instruction& i);       // {None} if `i` is not a call of a gw.* function
bool is_barrier(const llvm::Instruction& i);              // gw.barrier and the three barrier reductions
bool is_warp_op(const llvm::Instruction& i);              // the operations between lanes, gw.warp.sync .. gw.redux and gw.activemask
bool calls_runtime(const llvm::Function& f);              // gw_rt_*, or gw.trap, which becomes one
bool is_position(ir::Intr id);                            // tid .. nctaid, laneid, warpid, nwarpid: a value that depends only on where the thread is

// For people who work on this module: GW_VEC_DUMP=kernel shows every kernel that is about to become a tile function, GW_VEC_DUMP=module every finished module.
bool dump_requested(const char* what);

// ---- passes
// Runs function passes with one set of analysis managers per object.
class PassRunner {
 public:
  explicit PassRunner(llvm::TargetMachine* tm);
  ~PassRunner();
  void run(llvm::Function& f, llvm::function_ref<void(llvm::FunctionPassManager&)> add_passes);

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace gw::vec
