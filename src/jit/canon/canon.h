// canon.h - the steps of jit::canonicalise(). Private to gw_canonical.
//
// Every step is deterministic and leaves its own output alone, so the driver in canonical.cpp can repeat them until nothing changes.
#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/InstrTypes.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>

#include <optional>
#include <string>
#include <vector>

#include "base/kernel_info.h"
#include "base/kernel_ir.h"
#include "base/status.h"

namespace gw::jit::canon {

// The gw.* function that `i` calls, {None} for everything else.
ir::IntrInfo intrinsic_of(const llvm::Value& i);
bool calls_runtime(const llvm::Value& i, llvm::StringRef name);  // a direct call of an external function `name`

// --- structure.cpp: from "a kernel and its device functions" to one function with one exit
// Inlines every call to a function that is not (mutually) recursive, then deletes what the kernel cannot reach.
gwResult inline_calls(llvm::Function& kernel, std::string* why);
void drop_unreachable(llvm::Function& kernel);
// `unreachable` and gw.exit become branches to the return.
void lower_exits(llvm::Function& kernel);
void unify_returns(llvm::Function& f);
void lower_small_switches(llvm::Function& f);
// The attributes that kernel_ir.h promises, on every declaration, whatever the producer wrote.
void normalise_attributes(llvm::Module& m);
// No fact that PTX does not state: inbounds, TBAA, alias scopes.
void drop_foreign_assumptions(llvm::Function& f);
void drop_inbounds(llvm::Function& f);  // SROA likes to add it

// --- held_fp.cpp: floating-point arithmetic, hidden from LLVM's simplifier while it cleans up the integer part
// LLVM rewrites x * 1 to x, which is wrong where the multiplication flushes denormals, and turns fp code into other fp code. The canonical form promises neither
// happens, so instructions are replaced by calls of opaque functions, and restored afterwards with constants folded.
class HeldFp {
 public:
  explicit HeldFp(FtzMode ftz) : ftz_(ftz) {}
  void hold(llvm::Module& m);        // in every function that has a body
  bool release(llvm::Module& m);     // true if a constant was folded: another round may simplify more

 private:
  void hold(llvm::Function& f);
  bool release(llvm::Function& f);
  struct Op {
    unsigned opcode = 0;             // of a binary operator or FCmp
    bool contract = false;           // its flag
    llvm::CmpInst::Predicate pred = llvm::CmpInst::BAD_FCMP_PREDICATE;
    unsigned intrinsic = 0;          // or an intrinsic, if nonzero
  };
  llvm::Function* holder(llvm::Module& m, const Op& op, llvm::FunctionType* type);
  FtzMode ftz_;
  llvm::DenseMap<llvm::Function*, Op> ops_;
};
// `contract` flags are resolved once and for all: a product whose uses are all contractible sums becomes part of them as llvm.fma, every flag is dropped.
void resolve_contraction(llvm::Function& f);

// --- addresses.cpp
// Rewrites inttoptr(root + offset) into gep(root, offset), also through phis and selects, so that the root of every access is visible.
bool rebuild_addresses(llvm::Function& f, const KernelInfo& info);
// Where an address comes from: a slot load, a global variable, %shared, an alloca, or some other value.
const llvm::Value* address_root(const llvm::Value* pointer);

// --- slots.cpp
// One load per slot, at the top of the entry block and sorted, in place of all loads from constant offsets of %params and of .const variables. Position functions
// are called once, in the entry block.
gwResult hoist_slots(llvm::Function& f, std::string* why);
// (x + ctaid * ntid) + tid is regrouped so that the global id appears as one value.
bool gather_global_ids(llvm::Function& f);
// Fills info->globals and info->slots from the finished function.
void list_slots(const llvm::Function& f, KernelInfo* info);
// A load from a fixed place that is constant during the launch.
struct FixedLoad {
  const llvm::GlobalVariable* variable = nullptr;  // null: the parameter block
  uint64_t offset = 0;
  uint32_t size = 0;
};
std::optional<FixedLoad> fixed_load(const llvm::Instruction& i, const llvm::Function& f);
bool is_const_load(const llvm::Instruction& i);    // carries !gw.const

// --- facts.cpp
void recompute_flags(const llvm::Function& f, KernelInfo* info);

}  // namespace gw::jit::canon
