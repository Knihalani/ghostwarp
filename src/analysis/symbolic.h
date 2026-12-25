// symbolic.h - LLVM values as Expr trees: addresses, conditions, iteration counts. Private to module analysis.
#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/PostDominators.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/Function.h>

#include <vector>

#include "analysis/expr.h"

namespace gw::analysis {

// The analyses of LLVM that summaries need, for one function.
struct Analyses {
  explicit Analyses(llvm::Function& f)
      : library(llvm::Triple(f.getParent()->getTargetTriple())), tli(library), assumptions(f), dom(f), postdom(f), loops(dom), scev(f, tli, assumptions, dom, loops) {}
  llvm::TargetLibraryInfoImpl library;
  llvm::TargetLibraryInfo tli;
  llvm::AssumptionCache assumptions;
  llvm::DominatorTree dom;
  llvm::PostDominatorTree postdom;
  llvm::LoopInfo loops;
  llvm::ScalarEvolution scev;
};

// Where a value that is a load of a slot comes from: index into KernelInfo::slots, or -1.
int slot_of(const llvm::Value* v, const llvm::Function& f, const KernelInfo& info);

struct Address {
  enum Space : uint8_t { Global, Shared, Private, Params, Unknown } space = Unknown;
  int32_t slot = -1, global = -1;    // the root of a Global address
  Expr offset;                       // bytes from the root
  Expr guard = Expr::constant(0);    // when the address is this one of several alternatives
};

class Symbolic {
 public:
  Symbolic(llvm::Function& f, const KernelInfo& info, Analyses& a);

  // The addresses that `pointer` may have when `at` executes: one, or several if it is chosen by a select or a phi. Empty: too complicated.
  std::vector<Address> addresses(const llvm::Value* pointer, const llvm::BasicBlock* at);
  // >= 0 when `at` executes in this thread (for some iteration of the loops around it); contains Unknown when it might not even then.
  Expr guard(const llvm::BasicBlock* at);
  // Integer value as seen in `at`, sign-extended or zero-extended to 64 bits. Loop counters appear as Loop nodes.
  Expr value(const llvm::Value* v, const llvm::BasicBlock* at, bool is_signed);
  // Number of times the back edge of `loop` is taken; *exact is false if this is only an upper bound. Unknown if there is no bound.
  Expr backedges(const llvm::Loop* loop, bool* exact);

  const ExprBuilder& builder() const { return build_; }

 private:
  using Kind = Expr::Kind;
  void enter(const llvm::BasicBlock* at);
  Expr translate(const llvm::SCEV* s);
  Expr translate_value(const llvm::Value* v);
  Expr translate_instruction(const llvm::Instruction& i);
  Expr extended(const llvm::SCEV* s, bool is_signed);
  Expr last_iteration(const llvm::Loop* loop);
  Expr condition(const llvm::Value* v, bool want);
  Expr comparison(const llvm::Value* a, const llvm::Value* b, llvm::CmpInst::Predicate p);
  Expr opaque(const llvm::Value* v);
  Expr seal(const Expr& e) const;    // opaque symbols become Unknown
  Expr thread_in_block() const;
  bool split_root(const Expr& e, Address* out) const;
  bool alternatives(const Expr& e, const Expr& guard, int depth, std::vector<std::pair<Expr, Expr>>* out);

  llvm::Function& f_;
  const KernelInfo& info_;
  Analyses& a_;
  ExprBuilder build_;
  const llvm::BasicBlock* at_ = nullptr;
  llvm::DenseMap<const llvm::SCEV*, Expr> memo_;              // valid for at_
  llvm::DenseMap<const llvm::Loop*, int64_t> loop_ids_;
  std::vector<const llvm::Value*> opaque_;                    // meaning of the symbols from build_.opaque_base() on
  llvm::DenseMap<const llvm::Value*, int> opaque_index_;
  int depth_ = 0;
};

}  // namespace gw::analysis
