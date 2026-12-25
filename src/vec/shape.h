// shape.h - how the value of an expression differs between the threads of a tile, and which branches they may disagree on. Private to vec.
#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/DenseSet.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/IR/Dominators.h>

#include "vec/suspend.h"
#include "vec/tile.h"

namespace gw::vec {

// Along a row of lanes a value is uniform, or grows by a constant per lane, or varies. Between rows it is either the same or different.
struct Shape {
  enum Kind : uint8_t { Uniform, Strided, Varying } kind = Uniform;
  bool rows = false;    // differs between the rows of the tile
  int64_t stride = 0;   // Strided: value(lane) = value(0) + lane * stride, modulo 2^bits
  bool uniform() const { return kind == Uniform && !rows; }  // one value for the whole tile
  bool varying() const { return kind == Varying; }
  bool operator==(const Shape&) const = default;
  static Shape var() { return {Varying, true, 0}; }
};
Shape join(Shape a, Shape b);

// Which lane the 64-bit base of a strided 32-bit index is computed from. An index that is used only in addresses is assumed not to wrap between the active lanes:
// the accesses would lie 2^32 elements apart inside one allocation. Inactive lanes may be on the far side of a wrap ("if (i > 0) a[i - 1]" with an unsigned i),
// so the base must come from the side where addresses are plausible: non-negative indices.
enum class ExtendFrom : uint8_t { FirstLane, LastLane };
ExtendFrom extend_from(const llvm::Instruction& ext, int64_t stride);

// True if the use only contributes to the address of memory accesses.
bool address_use(const llvm::Use& u, int depth = 0);

class ShapeAnalysis {
 public:
  // `f` must be the result of finish_cfg(). `slots`: what gw.vec.restore returns, after split_at_suspensions().
  ShapeAnalysis(llvm::Function& f, const TileConfig& config, const SuspendPlan* slots);

  Shape of(const llvm::Value* v) const;
  bool divergent(const llvm::BasicBlock* bb) const { return divergent_branch_.contains(bb); }  // threads of the tile may take different successors
  bool divergent(const llvm::Loop* l) const { return divergent_loop_.contains(l); }            // they may leave in different iterations
  llvm::LoopInfo& loops() { return loops_; }
  llvm::DominatorTree& dom() { return dom_; }

 private:
  Shape transfer(const llvm::Instruction& i) const;
  Shape call(const llvm::CallInst& c) const;
  Shape extend(const llvm::Instruction& ext, Shape s) const;
  void branch_diverges(const llvm::BasicBlock* bb);
  void loop_diverges(const llvm::Loop* l);
  void spread(const llvm::Loop* level, llvm::ArrayRef<const llvm::BasicBlock*> targets, const llvm::BasicBlock* from);
  void set_join(const llvm::BasicBlock* bb);

  llvm::Function& f_;
  const TileConfig config_;
  const SuspendPlan* slots_;
  llvm::DominatorTree dom_;
  llvm::LoopInfo loops_;
  llvm::DenseMap<const llvm::BasicBlock*, unsigned> order_;   // reverse post-order
  std::vector<const llvm::BasicBlock*> blocks_;
  llvm::DenseMap<const llvm::Instruction*, Shape> shape_;
  llvm::DenseMap<const llvm::Instruction*, int> changes_;     // how often a shape was replaced
  llvm::DenseSet<const llvm::BasicBlock*> divergent_branch_, join_;
  llvm::DenseSet<const llvm::Loop*> divergent_loop_;
  bool changed_ = false;
};

}  // namespace gw::vec
