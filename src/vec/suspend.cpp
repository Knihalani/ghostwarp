#include "vec/suspend.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/ADT/SetVector.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <llvm/Transforms/Utils/SSAUpdater.h>

#include <algorithm>
#include <map>

#include "vec/plan.h"
#include "vec/prepare.h"
#include "vec/shape.h"

using namespace llvm;

namespace gw::vec {
namespace {

using ir::Intr;

struct Site {
  CallInst* call;
  SuspendPoint point;
  BasicBlock* resume = nullptr;  // where the state continues
};

SmallVector<CallInst*, 8> collect(Function& f, function_ref<bool(const Instruction&)> match) {
  SmallVector<CallInst*, 8> found;
  ReversePostOrderTraversal<Function*> rpo(&f);
  for (BasicBlock* bb : rpo) for (Instruction& i : *bb) if (match(i)) found.push_back(cast<CallInst>(&i));
  return found;
}

// Cheap, and the same value again if computed again.
bool recomputable(const Instruction& i) {
  if (launch_invariant(&i)) return true;
  const TileOpInfo op = tile_op(i);
  if (is_position(intrinsic(i).id) || op.op == TileOp::Gid || op.op == TileOp::Thread || op.op == TileOp::Lane || op.op == TileOp::Private || op.op == TileOp::State) return true;
  if (isa<PHINode>(i) || i.isTerminator() || i.mayReadOrWriteMemory() || isa<CallInst>(i) || isa<AllocaInst>(i)) return false;
  if (i.isIntDivRem() || i.getOpcode() == Instruction::FDiv || i.getOpcode() == Instruction::FRem || i.getType()->isStructTy()) return false;
  return isa<BinaryOperator>(i) || isa<CastInst>(i) || isa<GetElementPtrInst>(i) || isa<CmpInst>(i) || isa<SelectInst>(i) || isa<UnaryOperator>(i) || isa<FreezeInst>(i);
}

class Splitter {
 public:
  Splitter(Function& f, const TileConfig& config, const ShapeAnalysis& shapes, const Plan& plan)
      : f_(f), m_(*f.getParent()), config_(config), shapes_(shapes), plan_(plan), b_(f.getContext()) {}

  SuspendPlan run() {
    find_sites();
    if (sites_.empty()) return {};
    split_prologue();
    find_live_values();
    // What is known about values is about to become stale: settle the scope of every slot first.
    for (Site& s : sites_) for (Value* v : live_[&s]) slot_for(v, s);
    layout();
    dispatch();
    for (Site& s : sites_) park(s);
    reconnect();
    return std::move(plan_out_);
  }

 private:
  void find_sites() {
    const bool alone = config_.threads() == 1;
    for (CallInst* c : collect(f_, [&](const Instruction& i) { return is_barrier(i) || tile_op(i).op == TileOp::Strip || (alone && (is_warp_op(i) || tile_op(i).op == TileOp::Yield)); })) {
      SuspendPoint p;
      p.kind = is_barrier(*c) ? SuspendPoint::Barrier : is_warp_op(*c) ? SuspendPoint::Warp
               : tile_op(*c).op == TileOp::Strip ? SuspendPoint::Strip : SuspendPoint::Yield;
      p.all_arrive = plan_.all_live_threads(c->getParent());
      flags_needed_ |= !p.all_arrive || !plan_.item_of(c->getParent()).all_threads();
      sites_.push_back({c, p});
    }
    if (alone) flags_needed_ = false;
    for (Site& s : sites_) take_apart(s);
  }

  // Barriers and warp operations with operands and results become three things: ordinary code that leaves the operands, the bare site, and ordinary code behind
  // it that makes the result.
  void take_apart(const Site& s) {
    CallInst& c = *s.call;
    if (s.point.kind == SuspendPoint::Yield || (c.arg_empty() && c.use_empty())) return;
    BasicBlock *bb = c.getParent(), *next = bb->getTerminator()->getSuccessor(0);
    auto* behind = BasicBlock::Create(b_.getContext(), "result", &f_, next);
    bb->getTerminator()->setSuccessor(0, behind);
    next->replacePhiUsesWith(bb, behind);
    b_.SetInsertPoint(&c);
    if (s.point.kind == SuspendPoint::Warp) {
      give(c);
      b_.SetInsertPoint(behind);
      take(c);
    } else {
      const Intr id = intrinsic(c).id;
      if (id != Intr::Barrier) op(TileOp::Contribute, 0, {c.getArgOperand(0)});
      b_.SetInsertPoint(behind);
      if (id != Intr::Barrier) {
        Value *yes = op(TileOp::Total, 0), *all = op(TileOp::Total, 1);
        Value* result = id == Intr::BarrierPopc ? yes : id == Intr::BarrierAnd ? b_.CreateICmpEQ(yes, all) : b_.CreateICmpNE(yes, b_.getInt32(0));
        result->takeName(&c);
        c.replaceAllUsesWith(result);
      }
    }
    b_.CreateBr(next);
    for (Use& u : c.args()) u.set(Constant::getNullValue(u->getType()));
  }

  // The part of the entry block that can be executed again in every state: positions, slots and arithmetic on them. What is computed there need not be saved.
  void split_prologue() {
    BasicBlock& entry = f_.getEntryBlock();
    SmallVector<Instruction*, 32> prologue;
    SmallPtrSet<const Value*, 32> known;
    for (Instruction& i : entry) {
      if (i.isTerminator() || !recomputable(i)) continue;
      if (!all_of(i.operands(), [&](const Value* o) { return !isa<Instruction>(o) || known.contains(o); })) continue;
      known.insert(&i);
      prologue.push_back(&i);
    }
    start_ = entry.splitBasicBlock(entry.begin(), "start");
    for (Instruction* i : prologue) i->moveBefore(entry.getTerminator());
  }
  bool in_prologue(const Instruction* i) const { return i->getParent() == &f_.getEntryBlock(); }

  // Values that are needed behind each site.
  void find_live_values() {
    std::map<const BasicBlock*, SetVector<Value*>> live_in;
    auto candidate = [&](Value* v) { auto* i = dyn_cast<Instruction>(v); return i && !in_prologue(i); };
    auto live_out = [&](BasicBlock* bb) {
      SetVector<Value*> live;
      for (BasicBlock* s : successors(bb)) {
        for (Value* v : live_in[s]) live.insert(v);
        for (PHINode& phi : s->phis()) if (Value* v = phi.getIncomingValueForBlock(bb); candidate(v)) live.insert(v);
      }
      return live;
    };
    SmallVector<BasicBlock*, 32> order;
    for (BasicBlock* bb : post_order(&f_)) order.push_back(bb);
    for (bool changed = true; changed;) {
      changed = false;
      for (BasicBlock* bb : order) {
        SetVector<Value*> live = live_out(bb);
        for (Instruction& i : reverse(*bb)) {
          live.remove(&i);
          if (isa<PHINode>(i)) continue;
          for (Value* o : i.operands()) if (candidate(o)) live.insert(o);
        }
        if (live.size() != live_in[bb].size()) live_in[bb] = live, changed = true;
      }
    }
    for (Site& s : sites_) {
      SetVector<Value*> live = live_out(s.call->getParent());
      // A value that follows from others that are saved anyway, or from the prologue, is computed again instead.
      std::vector<Value*>& saved = live_[&s];
      for (Value* v : live) if (!follows(v, live, 0)) saved.push_back(v);
      for (Value* v : live) if (!is_contained(saved, v)) again_[&s].push_back(v);
    }
  }
  bool follows(Value* v, const SetVector<Value*>& live, int depth) const {
    auto* i = cast<Instruction>(v);
    if (depth > 4 || !recomputable(*i)) return false;
    return all_of(i->operands(), [&](Value* o) {
      auto* x = dyn_cast<Instruction>(o);
      return !x || in_prologue(x) || (live.contains(x) && !recomputable(*x)) || follows(x, live, depth + 1);
    });
  }

  void slot_for(Value* v, const Site& s) {
    if (v->getType()->isStructTy()) refuse("aggregate value across a barrier");
    const Shape shape = shapes_.of(v);
    ContextSlot::Scope scope = ContextSlot::PerThread;
    if (config_.threads() == 1) scope = ContextSlot::PerTile;
    else if (s.point.all_arrive && shape.kind == Shape::Uniform) scope = shape.rows ? ContextSlot::PerRow : ContextSlot::PerTile;
    auto [it, fresh] = slot_.try_emplace(v, int(plan_out_.slots.size()));
    if (fresh) plan_out_.slots.push_back({scope, v->getType(), 0});
    else plan_out_.slots[it->second].scope = std::max(plan_out_.slots[it->second].scope, scope);
  }

  void layout() {
    if (flags_needed_) {
      flag_ = int(plan_out_.slots.size());
      plan_out_.slots.push_back({ContextSlot::PerThread, b_.getInt1Ty(), 0});
    }
    const DataLayout& dl = m_.getDataLayout();
    std::vector<ContextSlot*> order;
    for (ContextSlot& s : plan_out_.slots) order.push_back(&s);
    std::stable_sort(order.begin(), order.end(), [](auto* a, auto* b) { return a->scope > b->scope; });  // vectors first: they stay aligned
    uint64_t at = 0;
    for (ContextSlot* s : order) {
      const uint64_t size = s->type->isIntegerTy(1) ? 1 : dl.getTypeAllocSize(s->type).getFixedValue();
      const uint64_t n = s->scope == ContextSlot::PerThread ? config_.threads() : s->scope == ContextSlot::PerRow ? config_.rows : 1;
      at = alignTo(at, s->scope == ContextSlot::PerThread && config_.threads() > 1 ? 64 : size);
      s->offset = at;
      at += size * n;
    }
    plan_out_.context_bytes = alignTo(at, 64);
  }

  CallInst* op(TileOp what, int index = 0, ArrayRef<Value*> args = {}, Type* type = nullptr) {
    return b_.CreateCall(declare_tile_op(m_, what, index, type), args);
  }
  Value* restore(int slot) { return op(TileOp::Restore, slot, {}, plan_out_.slots[slot].type); }
  void save(int slot, Value* v) { op(TileOp::Save, slot, {v}, plan_out_.slots[slot].type); }

  // entry: state 0 starts the thread, state k continues at site k. Threads that did not park where the others did have ended.
  void dispatch() {
    BasicBlock& entry = f_.getEntryBlock();
    entry.getTerminator()->eraseFromParent();
    b_.SetInsertPoint(&entry);
    Value* state = op(TileOp::State);
    for (size_t k = 0; k < sites_.size(); k++) {
      auto* yes = BasicBlock::Create(b_.getContext(), "resume", &f_);
      auto* no = BasicBlock::Create(b_.getContext(), "dispatch", &f_);
      b_.CreateCondBr(b_.CreateICmpEQ(state, b_.getInt32(uint32_t(k + 1))), yes, no);
      sites_[k].resume = yes;
      b_.SetInsertPoint(no);
    }
    if (flag_ >= 0) save(flag_, b_.getFalse());
    b_.CreateBr(start_);
  }

  // The site itself: save, park, return. And its continuation: restore, go on.
  void park(Site& s) {
    BasicBlock* bb = s.call->getParent();
    auto* leave = cast<BranchInst>(bb->getTerminator());
    BasicBlock* next = leave->getSuccessor(0);
    plan_out_.points.push_back(s.point);

    b_.SetInsertPoint(s.call);
    for (Value* v : live_[&s]) save(slot_[v], v);
    if (flag_ >= 0) save(flag_, b_.getTrue());
    op(TileOp::Park, int(plan_out_.points.size()));
    b_.CreateBr(plan_.return_block());

    BasicBlock* resume = s.resume;
    b_.SetInsertPoint(resume);
    if (flag_ >= 0) {
      Value* waited = restore(flag_);
      save(flag_, b_.getFalse());
      auto* go = BasicBlock::Create(b_.getContext(), "awake", &f_);
      b_.CreateCondBr(waited, go, plan_.return_block());
      b_.SetInsertPoint(go);
      resume = go;
    }
    s.resume = resume;
    for (Value* v : live_[&s]) here_[&s][v] = restore(slot_[v]);
    for (Value* v : again_[&s]) recompute(s, v);
    b_.CreateBr(next);
    next->replacePhiUsesWith(bb, resume);
    // Values that came to the phis through the barrier are now the restored ones.
    for (PHINode& phi : next->phis()) {
      const int k = phi.getBasicBlockIndex(resume);
      if (auto it = here_[&s].find(phi.getIncomingValue(k)); it != here_[&s].end()) phi.setIncomingValue(k, it->second);
    }
    s.call->eraseFromParent();
    leave->eraseFromParent();
  }

  // Before a warp operation of a tile of one thread: the operands that other lanes look at.
  void give(CallInst& c) {
    const Intr id = intrinsic(c).id;
    Value *number = b_.getInt64(0), *yes = b_.getFalse();
    if (id >= Intr::VoteAll && id <= Intr::VoteBallot) {
      yes = c.getArgOperand(0);
    } else if (id != Intr::WarpSync && id != Intr::ActiveMask) {
      Value* v = c.getArgOperand(0);
      if (v->getType()->isFloatingPointTy()) v = b_.CreateBitCast(v, b_.getIntNTy(v->getType()->getPrimitiveSizeInBits()));
      number = b_.CreateZExt(v, b_.getInt64Ty());
    }
    op(TileOp::Give, 0, {number, yes});
  }

  // Behind it: the result for this thread, by the definitions in the PTX manual.
  void take(CallInst& c) {
    const ir::IntrInfo what = intrinsic(c);
    if (what.id == Intr::WarpSync) return;
    Value* members = op(TileOp::Members);
    auto n = [&](uint32_t v) { return b_.getInt32(v); };
    if (what.id == Intr::ActiveMask) return c.replaceAllUsesWith(members);
    auto operand = [&](unsigned k) { return c.getArgOperand(k); };
    Value *mask = operand(c.arg_size() - 1), *result = nullptr;
    auto pair = [&](Value* v, Value* flag) {
      for (User* u : make_early_inc_range(c.users())) {
        auto* e = cast<ExtractValueInst>(u);  // see take_aggregates_apart() in prepare.cpp
        e->replaceAllUsesWith(e->getIndices()[0] == 0 ? v : flag);
        e->eraseFromParent();
      }
    };
    switch (what.id) {
      case Intr::VoteAll: case Intr::VoteAny: case Intr::VoteUni: case Intr::VoteBallot: {
        Value* yes = op(TileOp::Yes);
        Value* no = b_.CreateAnd(b_.CreateAnd(members, b_.CreateNot(yes)), mask);
        yes = b_.CreateAnd(b_.CreateAnd(members, yes), mask);
        Value *all = b_.CreateICmpEQ(no, n(0)), *none = b_.CreateICmpEQ(yes, n(0));
        result = what.id == Intr::VoteBallot ? yes : what.id == Intr::VoteAll ? all : what.id == Intr::VoteAny ? b_.CreateNot(none) : b_.CreateOr(all, none);
        break;
      }
      case Intr::MatchAny: case Intr::MatchAll: {
        Value* equal = b_.CreateAnd(op(TileOp::Same, 0, {operand(0)}), mask);
        Value* everyone = b_.CreateAnd(members, mask);
        Value* all = b_.CreateICmpEQ(equal, everyone);
        if (what.id == Intr::MatchAny) return pair(equal, b_.CreateICmpNE(equal, n(0)));
        return pair(b_.CreateSelect(all, everyone, n(0)), all);
      }
      case Intr::Redux: {
        Type* t = c.getType();
        Value* everyone = b_.CreateAnd(members, mask);
        BasicBlock* before = b_.GetInsertBlock();
        do_while(b_, "lanes", [&] {
          PHINode *l = b_.CreatePHI(b_.getInt32Ty(), 2, "lane"), *total = b_.CreatePHI(t, 2, "total");
          Value* v = b_.CreateTrunc(op(TileOp::Peer, 0, {l}), b_.getIntNTy(t->getPrimitiveSizeInBits()));
          Value* in = b_.CreateICmpNE(b_.CreateAnd(everyone, b_.CreateShl(n(1), l)), n(0));
          result = b_.CreateSelect(in, combine(what, total, b_.CreateBitCast(v, t)), total);
          Value* next = b_.CreateAdd(l, n(1));
          l->addIncoming(n(0), before), l->addIncoming(next, b_.GetInsertBlock());
          total->addIncoming(neutral_element(what, t), before), total->addIncoming(result, b_.GetInsertBlock());
          return b_.CreateICmpULT(next, n(32));
        });
        break;
      }
      case Intr::ShflUp: case Intr::ShflDown: case Intr::ShflBfly: case Intr::ShflIdx: {
        Value* lane = b_.CreateAnd(op(TileOp::Thread), 31);
        Value *b = b_.CreateAnd(operand(1), 31), *control = operand(2);
        Value *clamp = b_.CreateAnd(control, 31), *split = b_.CreateAnd(b_.CreateLShr(control, 8), 31);
        Value *low = b_.CreateAnd(lane, split), *high = b_.CreateOr(low, b_.CreateAnd(clamp, b_.CreateNot(split)));
        Value* from = what.id == Intr::ShflUp     ? b_.CreateSub(lane, b)
                      : what.id == Intr::ShflDown ? b_.CreateAdd(lane, b)
                      : what.id == Intr::ShflBfly ? b_.CreateXor(lane, b)
                                                  : b_.CreateOr(low, b_.CreateAnd(b, b_.CreateNot(split)));
        Value* valid = what.id == Intr::ShflUp ? b_.CreateICmpSGE(from, high) : b_.CreateICmpSLE(from, high);
        return pair(b_.CreateTrunc(op(TileOp::Peer, 0, {b_.CreateSelect(valid, from, lane)}), b_.getInt32Ty()), valid);
      }
      default: refuse("warp operation " + callee_name(c).str());
    }
    c.replaceAllUsesWith(result);
  }
  Value* combine(ir::IntrInfo what, Value* x, Value* y) {
    const bool fp = x->getType()->isFloatingPointTy();
    switch (what.op) {
      case ir::Op::Add: return fp ? b_.CreateFAdd(x, y) : b_.CreateAdd(x, y);
      case ir::Op::Mul: if (!fp) return b_.CreateMul(x, y); break;
      case ir::Op::And: return b_.CreateAnd(x, y);
      case ir::Op::Or: return b_.CreateOr(x, y);
      case ir::Op::Xor: return b_.CreateXor(x, y);
      case ir::Op::Min: case ir::Op::Max: {
        const bool max = what.op == ir::Op::Max;
        if (fp) return fp_min_max(b_, x, y, max);
        const auto id = max ? (what.is_signed ? Intrinsic::smax : Intrinsic::umax) : (what.is_signed ? Intrinsic::smin : Intrinsic::umin);
        return b_.CreateBinaryIntrinsic(id, x, y);
      }
      default: break;
    }
    refuse("warp reduction");
  }
  Value* recompute(Site& s, Value* v) {
    auto* i = dyn_cast<Instruction>(v);
    if (!i || in_prologue(i)) return v;
    Value*& made = here_[&s][v];
    if (made) return made;
    Instruction* copy = i->clone();
    for (Use& u : copy->operands()) if (!isa<Function>(u)) u.set(recompute(s, u));
    copy->dropPoisonGeneratingFlagsAndMetadata();
    b_.Insert(copy, i->getName());
    return here_[&s][v] = copy;
  }

  // Uses that can be reached both directly and through a continuation get the value of whichever way was taken.
  void reconnect() {
    SetVector<Value*> all;
    for (Site& s : sites_) for (auto& [v, made] : here_[&s]) all.insert(v);
    for (Value* v : all) {
      auto* def = cast<Instruction>(v);
      SmallVector<Use*, 8> uses;
      for (Use& u : def->uses()) {
        auto* user = cast<Instruction>(u.getUser());
        const BasicBlock* at = isa<PHINode>(user) ? cast<PHINode>(user)->getIncomingBlock(u) : user->getParent();
        if (at != def->getParent()) uses.push_back(&u);
      }
      if (uses.empty()) continue;
      SSAUpdater ssa;
      ssa.Initialize(def->getType(), def->getName());
      ssa.AddAvailableValue(def->getParent(), def);
      for (Site& s : sites_) if (auto it = here_[&s].find(v); it != here_[&s].end()) ssa.AddAvailableValue(s.resume, it->second);
      for (Use* u : uses) ssa.RewriteUseAfterInsertions(*u);
    }
  }

  Function& f_;
  Module& m_;
  const TileConfig config_;
  const ShapeAnalysis& shapes_;
  const Plan& plan_;
  Builder b_;
  std::vector<Site> sites_;
  BasicBlock* start_ = nullptr;
  std::map<const Site*, std::vector<Value*>> live_, again_;  // saved, recomputed
  std::map<const Site*, MapVector<Value*, Value*>> here_;    // values as they are after the site
  std::map<Value*, int> slot_;
  int flag_ = -1;                                            // slot of "this thread is waiting"
  bool flags_needed_ = false;
  SuspendPlan plan_out_;
};

}  // namespace

SuspendPlan split_at_suspensions(Function& f, const TileConfig& config, const ShapeAnalysis& shapes, const Plan& plan) {
  return Splitter(f, config, shapes, plan).run();
}

bool barriers_are_uniform(const Function& f, const Plan& plan) {
  for (const BasicBlock& bb : f) {
    for (const Instruction& i : bb) if (is_barrier(i) && !plan.all_live_threads(&bb)) return false;
  }
  return true;
}

void remove_barriers(Function& f) {
  Module& m = *f.getParent();
  for (CallInst* c : collect(f, is_barrier)) {
    Builder b(c);
    auto count = [&](Value* v) { return b.CreateCall(declare_tile_op(m, TileOp::Count), {v}); };
    switch (intrinsic(*c).id) {
      case Intr::BarrierPopc: c->replaceAllUsesWith(count(c->getArgOperand(0))); break;
      case Intr::BarrierAnd: c->replaceAllUsesWith(b.CreateICmpEQ(count(b.CreateNot(c->getArgOperand(0))), b.getInt32(0))); break;
      case Intr::BarrierOr: c->replaceAllUsesWith(b.CreateICmpNE(count(c->getArgOperand(0)), b.getInt32(0))); break;
      default: break;
    }
    c->eraseFromParent();
  }
}

}  // namespace gw::vec
