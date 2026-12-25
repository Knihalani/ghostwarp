// plan.h - partial linearisation of the control flow (after Moll and Hack, "Partial control-flow linearization", PLDI 2018). Private to vec.
//
// All threads of a tile walk through the kernel together. Where they may disagree on a branch, both sides are executed one after the other, each with the mask
// of the threads that belong there; a branch that they agree on stays a branch.
//
// The blocks of every loop, with inner loops collapsed to one item, are put into an order that is topological and in which each item is followed
// immediately by all items it dominates. Walking through this order, each item carries the set of items that some threads still have to visit
// ("pending"). A divergent branch continues at the first item of its successors and the pending ones, and the rest stays pending; a uniform branch does the same for
// each successor on its own. An item without pending items is executed by all threads that are in the loop: its mask is that of the loop.
#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallVector.h>

#include <memory>
#include <vector>

#include "vec/shape.h"

namespace gw::vec {

struct Level;

struct Item {
  llvm::BasicBlock* block = nullptr;   // exactly one of block and loop is set
  std::unique_ptr<Level> loop;
  int index = 0;                       // position in Level::items
  llvm::SmallVector<int, 4> pending;   // sorted indices of items at the same level
  int meets = 0;                       // the next item to which all threads come that are here, in this iteration; Level::left() if there is none
  bool all_threads() const { return pending.empty(); }  // that are in the loop
};

// The body of a loop, or of the function.
struct Level {
  llvm::Loop* loop = nullptr;          // null: the function
  Level* parent = nullptr;
  int index_in_parent = 0;
  bool divergent = false;              // threads leave the loop in different iterations. Then "has left" is pending behind the first such exit
  std::vector<Item> items;             // in order. The header comes first and the latch last
  llvm::SmallVector<llvm::BasicBlock*, 2> exits;  // blocks outside the loop that it leaves to
  int left() const { return int(items.size()); }  // stands for "outside this loop" in lists of items
};

class Plan {
 public:
  Plan(llvm::Function& f, ShapeAnalysis& shapes);

  Level& root() { return *root_; }
  Level& level_of(const llvm::BasicBlock* bb) const { return *where_.lookup(bb).first; }
  const Item& item_of(const llvm::BasicBlock* bb) const { auto w = where_.lookup(bb); return w.first->items[w.second]; }
  // The item at `level` that is or contains `bb`; -1 if bb is outside.
  int item_at(const Level& level, const llvm::BasicBlock* bb) const;

  // Where the successors of an item at `level` are, without the back edge.
  llvm::SmallVector<int, 4> targets(const Level& level, llvm::ArrayRef<llvm::BasicBlock*> successors) const;

  // Next item and what is pending there, for threads that go to one of `targets` while others wait for `pending`.
  struct Step { int next = -1; llvm::SmallVector<int, 4> pending; };
  static Step step(llvm::ArrayRef<int> pending, llvm::ArrayRef<int> targets);

  // The block whose mask `bb` shares because both are executed by the same threads: itself, or a dominator. Null: the mask of the level (all threads that
  // are in the loop or function).
  llvm::BasicBlock* mask_leader(llvm::BasicBlock* bb) const;

  // `bb` ends with a barrier: all threads that will ever come to a barrier again execute `bb` together.
  bool all_live_threads(const llvm::BasicBlock* bb) const;
  // No thread of the tile is anywhere else while `bb` is executed: neither in another block of the same loop, nor behind it, nor has any thread returned.
  bool all_threads(const llvm::BasicBlock* bb) const;
  llvm::BasicBlock* return_block() const { return return_; }

 private:
  void build(Level& level);
  void walk(Level& level);

  llvm::Function& f_;
  ShapeAnalysis& shapes_;
  std::unique_ptr<Level> root_;
  llvm::BasicBlock* return_ = nullptr;
  llvm::DenseSet<const llvm::BasicBlock*> before_barrier_;   // blocks from which a barrier can be reached
  llvm::DenseMap<const llvm::BasicBlock*, std::pair<Level*, int>> where_;
};

}  // namespace gw::vec
