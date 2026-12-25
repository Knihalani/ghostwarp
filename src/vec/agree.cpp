#include "vec/agree.h"

#include <llvm/ADT/SetVector.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include "vec/plan.h"
#include "vec/prepare.h"
#include "vec/shape.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace gw::vec {
namespace {

constexpr const char* kMixed = "gw.vec.mixed";  // metadata of branches on the way of tiles whose threads do not agree. They need no copies

// What a condition says that depends on nothing but the position of the thread.
enum class Guess { None /* it depends on something else */, Either, False, True };

Guess guess(const Value* v, const ShapeAnalysis& shapes) {
  const Value *x, *y;
  if (match(v, m_Not(m_Value(x)))) {
    const Guess g = guess(x, shapes);
    return g == Guess::True ? Guess::False : g == Guess::False ? Guess::True : g;
  }
  const bool is_and = match(v, m_LogicalAnd(m_Value(x), m_Value(y)));
  if (is_and || match(v, m_LogicalOr(m_Value(x), m_Value(y)))) {
    const Guess a = guess(x, shapes), b = guess(y, shapes), decides = is_and ? Guess::False : Guess::True;
    if (a == Guess::None || b == Guess::None) return Guess::None;
    if (a == decides || b == decides) return decides;
    return a == Guess::Either ? b : b == Guess::Either ? a : a;
  }
  if (shapes.of(v).uniform()) return Guess::Either;
  const auto* c = dyn_cast<ICmpInst>(v);
  if (!c || shapes.of(c->getOperand(0)).varying() || shapes.of(c->getOperand(1)).varying()) return Guess::None;
  return c->getPredicate() == CmpInst::ICMP_EQ ? Guess::False : c->getPredicate() == CmpInst::ICMP_NE ? Guess::True : Guess::Either;
}

// Notes that `v` has the given value in the copy, and what follows for the conditions that it consists of.
void assume(Value* v, bool value, ValueToValueMapTy& map) {
  Value *x, *y;
  map[v] = ConstantInt::getBool(v->getContext(), value);
  if (match(v, m_Not(m_Value(x)))) return assume(x, !value, map);
  if (value ? match(v, m_LogicalAnd(m_Value(x), m_Value(y))) : match(v, m_LogicalOr(m_Value(x), m_Value(y)))) assume(x, value, map), assume(y, value, map);
}

// The blocks that can be reached from `first`, without the return block.
SetVector<BasicBlock*> rest_of_kernel(BasicBlock* first, const BasicBlock* last) {
  SetVector<BasicBlock*> region;
  if (first == last) return region;
  region.insert(first);
  for (size_t n = 0; n < region.size(); n++) for (BasicBlock* s : successors(region[n])) if (s != last) region.insert(s);
  return region;
}

int size_of(const SetVector<BasicBlock*>& region) {
  int n = 0;
  for (const BasicBlock* bb : region) n += int(bb->size());
  return n;
}

// Threads that all take successor `side` at the end of `at` go through a copy of `region`, which begins there.
void copy_for(BasicBlock* at, int side, const SetVector<BasicBlock*>& region) {
  Function& f = *at->getParent();
  auto* br = cast<BranchInst>(at->getTerminator());
  Value* condition = br->getCondition();
  BasicBlock* first = br->getSuccessor(unsigned(side));
  BasicBlock* otherwise = SplitBlock(at, br);

  ValueToValueMapTy map;
  assume(condition, side == 0, map);
  SmallVector<BasicBlock*, 16> copies;
  for (BasicBlock* bb : region) {
    BasicBlock* c = CloneBasicBlock(bb, map, ".agreed", &f);
    map[bb] = c;
    copies.push_back(c);
  }
  remapInstructionsInBlocks(copies, map);
  const SmallPtrSet<BasicBlock*, 16> inside(copies.begin(), copies.end());
  auto* new_first = cast<BasicBlock>(map[first]);
  for (BasicBlock* c : copies) {
    for (PHINode& p : make_early_inc_range(c->phis())) {
      for (unsigned k = p.getNumIncomingValues(); k-- > 0;) {
        if (inside.contains(p.getIncomingBlock(k))) continue;
        if (c == new_first && p.getIncomingBlock(k) == otherwise) p.setIncomingBlock(k, at);
        else p.removeIncomingValue(k, false);
      }
    }
  }
  Instruction* end = at->getTerminator();
  Builder b(end);
  Value* wanted = side == 0 ? condition : b.CreateNot(condition);
  b.CreateCondBr(b.CreateCall(declare_tile_op(*f.getParent(), TileOp::All), {wanted}), new_first, otherwise);
  end->eraseFromParent();
  for (BasicBlock* bb : rest_of_kernel(otherwise, nullptr)) bb->getTerminator()->setMetadata(kMixed, MDNode::get(f.getContext(), {}));
}

// Copies for the first branch that is worth it. Returns the number of new instructions, 0 if there is none.
int copy_once(Function& f, const TileConfig& config, int budget) {
  ShapeAnalysis shapes(f, config, nullptr);
  Plan plan(f, shapes);
  for (const Item& item : plan.root().items) {
    if (!item.block || !item.all_threads() || !shapes.divergent(item.block)) continue;
    auto* br = dyn_cast<BranchInst>(item.block->getTerminator());
    if (!br || !br->isConditional() || br->getMetadata(kMixed)) continue;
    const Guess g = guess(br->getCondition(), shapes);
    if (g == Guess::None) continue;
    const SetVector<BasicBlock*> ways[2] = {rest_of_kernel(br->getSuccessor(0), plan.return_block()), rest_of_kernel(br->getSuccessor(1), plan.return_block())};
    const int side = g == Guess::True ? 0 : g == Guess::False ? 1 : size_of(ways[0]) >= size_of(ways[1]) ? 0 : 1;
    const int size = size_of(ways[side]);
    if (size == 0 || size > budget) continue;
    copy_for(item.block, side, ways[side]);
    return size;
  }
  return 0;
}

}  // namespace

bool copy_agreeing_paths(Function& f, const TileConfig& config, int budget, PassRunner& passes) {
  bool changed = false;
  for (int n = 0; n < 8; n++) {
    const int added = copy_once(f, config, budget);
    if (!added) break;
    budget -= added;
    changed = true;
    passes.run(f, [](FunctionPassManager& p) { p.addPass(SimplifyCFGPass()); p.addPass(EarlyCSEPass(false)); });
    finish_cfg(f, passes);
  }
  return changed;
}

}  // namespace gw::vec
