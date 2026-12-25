#include "vec/plan.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/Instructions.h>

#include <algorithm>
#include <functional>
#include <map>

using namespace llvm;

namespace gw::vec {

Plan::Plan(Function& f, ShapeAnalysis& shapes) : f_(f), shapes_(shapes) {
  for (BasicBlock& bb : f) if (isa<ReturnInst>(bb.getTerminator())) return_ = &bb;
  if (!return_) refuse("the kernel never returns");
  SmallVector<const BasicBlock*, 16> work;
  for (BasicBlock& bb : f) if (any_of(bb, is_barrier)) work.push_back(&bb);
  while (!work.empty()) {
    const BasicBlock* bb = work.pop_back_val();
    if (before_barrier_.insert(bb).second) work.append(pred_begin(bb), pred_end(bb));
  }
  root_ = std::make_unique<Level>();
  build(*root_);
  for (BasicBlock& bb : f) if (!where_.contains(&bb)) refuse("internal error: unreachable block");
  walk(*root_);
}

int Plan::item_at(const Level& level, const BasicBlock* bb) const {
  auto [at, index] = where_.lookup(bb);
  while (at && at != &level) index = at->index_in_parent, at = at->parent;
  return at ? index : -1;
}

// Collects the items of a level and puts them in order.
void Plan::build(Level& level) {
  LoopInfo& loops = shapes_.loops();
  level.divergent = level.loop && shapes_.divergent(level.loop);
  if (level.loop) level.loop->getUniqueExitBlocks(level.exits);

  // The blocks that stand for the items, in reverse post-order: a loop is represented by its header.
  std::vector<BasicBlock*> heads;
  auto head_of = [&](BasicBlock* bb) -> BasicBlock* {  // null: not inside this level
    if (level.loop && !level.loop->contains(bb)) return nullptr;
    Loop* l = loops.getLoopFor(bb);
    if (l == level.loop) return bb;
    while (l->getParentLoop() != level.loop) l = l->getParentLoop();
    return l->getHeader();
  };
  ReversePostOrderTraversal<Function*> rpo(&f_);
  for (BasicBlock* bb : rpo) if (head_of(bb) == bb) heads.push_back(bb);

  // An item's parent is the item that contains its immediate dominator. Visiting this tree depth first keeps an item and everything it dominates together, and
  // siblings in reverse post-order keep the order topological: only the root of a subtree can be entered from outside.
  // Reverse post-order interleaves inner loops with what follows them, but the headers alone are in topological order.
  std::map<BasicBlock*, std::vector<BasicBlock*>> children;
  std::vector<BasicBlock*> ordered;
  for (size_t i = 1; i < heads.size(); i++) children[head_of(shapes_.dom().getNode(heads[i])->getIDom()->getBlock())].push_back(heads[i]);
  std::function<void(BasicBlock*)> visit = [&](BasicBlock* bb) {
    ordered.push_back(bb);
    for (BasicBlock* c : children[bb]) visit(c);
  };
  visit(heads[0]);

  level.items.resize(ordered.size());
  for (size_t i = 0; i < ordered.size(); i++) {
    Item& item = level.items[i];
    item.index = int(i);
    Loop* l = loops.getLoopFor(ordered[i]);
    if (l == level.loop) {
      item.block = ordered[i];
      where_[ordered[i]] = {&level, int(i)};
    } else {
      item.loop = std::make_unique<Level>();
      item.loop->loop = l;
      item.loop->parent = &level;
      item.loop->index_in_parent = int(i);
      build(*item.loop);
    }
  }
}

Plan::Step Plan::step(ArrayRef<int> pending, ArrayRef<int> targets) {
  SmallVector<int, 8> all(pending.begin(), pending.end());
  all.append(targets.begin(), targets.end());
  std::sort(all.begin(), all.end());
  all.erase(std::unique(all.begin(), all.end()), all.end());
  Step s;
  if (all.empty()) return s;
  s.next = all[0];
  s.pending.assign(all.begin() + 1, all.end());
  return s;
}

SmallVector<int, 4> Plan::targets(const Level& level, ArrayRef<BasicBlock*> successors) const {
  SmallVector<int, 4> list;
  for (BasicBlock* to : successors) {
    if (level.loop && to == level.loop->getHeader()) continue;
    const int t = item_at(level, to);
    if (t >= 0) list.push_back(t);
    else if (level.divergent) list.push_back(level.left());
  }
  return list;
}

void Plan::walk(Level& level) {
  auto add = [&](const Step& s) {
    if (s.next < 0 || s.next == level.left()) return;
    auto& p = level.items[s.next].pending;
    p.append(s.pending.begin(), s.pending.end());
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
  };
  const int none = level.left();
  std::vector<SmallVector<int, 4>> next(level.items.size());
  for (Item& item : level.items) {
    SmallVector<BasicBlock*, 4> to;
    bool diverges;
    if (item.block) {
      to.append(succ_begin(item.block), succ_end(item.block));
      diverges = shapes_.divergent(item.block);
    } else {
      walk(*item.loop);
      to.append(item.loop->exits.begin(), item.loop->exits.end());
      diverges = item.loop->divergent;
    }
    const auto list = targets(level, to);
    for (int t : list) if (t <= item.index) refuse("control flow is not reducible");
    if (diverges || list.empty()) add(step(item.pending, list));
    else for (int t : list) add(step(item.pending, t));

    next[item.index] = list;
    // If the threads agree to leave or to begin the next iteration, nobody comes to the rest of the items. If they disagree, some do without the others.
    const bool some_leave = any_of(to, [&](const BasicBlock* bb) { return (level.loop && bb == level.loop->getHeader()) || item_at(level, bb) < 0; });
    if (list.empty() || (some_leave && diverges)) next[item.index].push_back(none);
  }
  for (Item& item : reverse(level.items)) {
    int a = next[item.index][0];
    for (int b : next[item.index]) while (a != b) a < b ? a = level.items[a].meets : b = level.items[b].meets;
    item.meets = a;
  }
}

BasicBlock* Plan::mask_leader(BasicBlock* bb) const {
  if (item_of(bb).all_threads()) return nullptr;
  // The highest dominator in the same loop from which all threads come to bb in the same iteration. Being a post-dominator is not enough: some threads could take
  // another turn of the loop, or of the one around it, first.
  BasicBlock* leader = bb;
  const Level& level = level_of(bb);
  const int here = where_.lookup(bb).second;
  for (auto* node = shapes_.dom().getNode(bb)->getIDom(); node; node = node->getIDom()) {
    BasicBlock* d = node->getBlock();
    if (level.loop && !level.loop->contains(d)) break;
    if (&level_of(d) != &level) continue;
    int at = where_.lookup(d).second;
    while (at < here) at = level.items[at].meets;
    if (at != here) break;
    leader = d;
  }
  return leader;
}

bool Plan::all_threads(const BasicBlock* bb) const {
  const Level* level = &level_of(bb);
  for (int index = where_.lookup(bb).second; level; index = level->index_in_parent, level = level->parent)
    if (level->divergent || !level->items[index].all_threads()) return false;
  return true;
}

bool Plan::all_live_threads(const BasicBlock* bb) const {
  const Level* level = &level_of(bb);
  int index = where_.lookup(bb).second;
  while (true) {
    if (level->divergent) return false;
    for (int p : level->items[index].pending) {
      const Item& item = level->items[p];
      if (before_barrier_.contains(item.block ? item.block : item.loop->loop->getHeader())) return false;
    }
    if (!level->parent) return true;
    index = level->index_in_parent;
    level = level->parent;
  }
}

}  // namespace gw::vec
