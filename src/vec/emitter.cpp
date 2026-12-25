// emitter.cpp - control flow, masks and the representation of values. See emitter.h.
#include "vec/emitter.h"

#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>

using namespace llvm;

namespace gw::vec {
namespace {

// Broken representations are reported here, with the name of the value, and not as a crash somewhere inside LLVM.
[[noreturn]] void missing(const char* what, const Value* v) {
  std::string text;
  raw_string_ostream(text) << "internal error: no " << what << " for " << *v;
  refuse(text.substr(0, 200));
}

}  // namespace

Function* vectorize(Function& f, const TileConfig& config, const SuspendPlan& suspend, ShapeAnalysis& shapes, Plan& plan, const EmitOptions& options,
                    const std::string& name) {
  return Emitter(f, config, suspend, shapes, plan, options).run(name);
}

Emitter::Emitter(Function& f, const TileConfig& config, const SuspendPlan& suspend, ShapeAnalysis& shapes, Plan& plan, const EmitOptions& options)
    : f_(f), t_(config), lanes_(config.lanes), parts_(config.parts), rows_(config.rows), suspend_(suspend), shapes_(shapes), plan_(plan), options_(options),
      m_(*f.getParent()), dl_(m_.getDataLayout()), b_(f.getContext()) {}

BasicBlock* Emitter::new_block(const Twine& name) { return BasicBlock::Create(b_.getContext(), name, out_); }

Function* Emitter::run(const std::string& name) {
  out_ = Function::Create(tile_type(b_.getContext()), Function::InternalLinkage, name, m_);
  out_->addFnAttr(Attribute::NoUnwind);
  if (options_.avx512) {
    out_->addFnAttr("prefer-vector-width", "512");
    out_->addFnAttr("min-legal-vector-width", "512");
  }
  for (unsigned a : {kLaunchArg, kParamsArg, kSharedArg, kContextArg}) out_->addParamAttr(a, Attribute::NoAlias);
  for (unsigned a : {kLaunchArg, kParamsArg}) out_->addParamAttr(a, Attribute::ReadOnly);
  static constexpr const char* kArgNames[kTileArgs] = {"launch", "worker", "params", "shared", "context", "aux", "state", "x", "y", "z",
                                                       "bx", "by", "bz", "count", "row_count"};
  for (unsigned a = 0; a < kTileArgs; a++) out_->getArg(a)->setName(kArgNames[a]);

  if (dump_requested("kernel")) errs() << "; ---- " << name << ": " << rows_ << " rows, " << parts_ << " parts, " << lanes_ << " lanes\n" << f_ << "\n";

  find_slots();
  decide_guards();
  entry();
  emit_level(plan_.root());
  std::string why;
  raw_string_ostream os(why);
  if (verifyFunction(*out_, &os)) refuse("internal error: invalid code for " + f_.getName().str() + ": " + os.str().substr(0, 300));
  return out_;
}

// ---- preparation ------------------------------------------------------------------------------------------------------------------------------------------

void Emitter::find_slots() {
  for (BasicBlock& bb : f_) leader_[&bb] = plan_.mask_leader(&bb);
  for (BasicBlock& bb : f_) {
    // A block with a mask of its own, or where different paths meet: its slots start afresh in the closest dominator of the same loop.
    if (&bb == &f_.getEntryBlock()) continue;
    if (leader_[&bb] != &bb && !isa<PHINode>(bb.front())) continue;
    if (shapes_.loops().isLoopHeader(&bb)) continue;
    const Level& level = plan_.level_of(&bb);
    auto* node = shapes_.dom().getNode(&bb)->getIDom();
    while (&plan_.level_of(node->getBlock()) != &level) node = node->getIDom();
    reset_at_[node->getBlock()].push_back(&bb);
  }
}

// Is executing `bb` harmful, or needlessly slow, when no thread is there? Operations on vectors are masked; scalar code, loops and branches are not.
bool Emitter::needs_guard(const BasicBlock& bb) const {
  const auto* br = dyn_cast<BranchInst>(bb.getTerminator());
  if (br && br->isConditional() && !shapes_.divergent(&bb)) return true;
  for (const BasicBlock* s : successors(&bb)) if (shapes_.loops().isLoopHeader(s) && !shapes_.loops().getLoopFor(s)->contains(&bb)) return true;
  for (const Instruction& i : bb) {
    if (isa<PHINode>(i) || i.isTerminator()) continue;
    const TileOpInfo op = tile_op(i);
    if (op.op != TileOp::None && op.op != TileOp::Restore) {
      if (!is_position(intrinsic(i).id) && op.op != TileOp::Gid && op.op != TileOp::Thread && op.op != TileOp::Lane && op.op != TileOp::Private) return true;
      continue;
    }
    if (const auto* l = dyn_cast<LoadInst>(&i)) {
      if (shapes_.of(l->getPointerOperand()).kind == Shape::Uniform) return true;
    } else if (const auto* s = dyn_cast<StoreInst>(&i)) {
      if (shapes_.of(s->getPointerOperand()).kind == Shape::Uniform) return true;
    } else if (isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i) || isa<FenceInst>(i)) {
      return true;
    } else if (i.isIntDivRem() && !shapes_.of(&i).varying() && !isa<Constant>(i.getOperand(1))) {
      return true;
    } else if (const auto* c = dyn_cast<CallInst>(&i)) {
      if (isa<IntrinsicInst>(c)) continue;
      if (!c->doesNotAccessMemory()) return true;
    }
  }
  return false;
}

void Emitter::decide_guards() {
  DenseMap<const BasicBlock*, int> cost;
  for (BasicBlock& bb : f_) {
    BasicBlock* l = leader_[&bb];
    if (!l) continue;
    int& c = cost[l];
    for (const Instruction& i : bb) {
      if (isa<PHINode>(i) || i.isTerminator() || shapes_.of(&i).kind != Shape::Varying) continue;
      const bool slow = i.isIntDivRem() || isa<LoadInst>(i) || i.getOpcode() == Instruction::FDiv || (isa<CallInst>(i) && !isa<IntrinsicInst>(i));
      c += (slow ? 8 : 1) * parts_ * rows_of(&i);
    }
    if (c > options_.guard_cost || needs_guard(bb)) guarded_.insert(l);
  }
}

SmallVector<AllocaInst*, 8> Emitter::mask_slots(const Twine& name) {
  SmallVector<AllocaInst*, 8> s;
  for (int i = 0; i < rows_ * parts_; i++) s.push_back(entry_alloca(b_, wide(b_.getInt1Ty()), name));
  return s;
}

void Emitter::entry() {
  BasicBlock* top = new_block("entry");
  b_.SetInsertPoint(top);
  result_ = entry_alloca(b_, b_.getInt32Ty(), "result");
  b_.CreateStore(b_.getInt32(0), result_);
  dummy_ = entry_alloca(b_, ArrayType::get(b_.getInt8Ty(), 64), "dummy", 64);
  b_.CreateMemSet(dummy_, b_.getInt8(0), 64, Align(64));

  for (BasicBlock& bb : f_) {
    if (leader_[&bb] == &bb) mask_slot_[&bb] = mask_slots(bb.getName() + ".mask");
    for (PHINode& phi : bb.phis()) {
      if (phi.getType()->isStructTy()) refuse("aggregate value in a register");
      auto& slots = phi_slot_[&phi];
      const bool vectors = shapes_.of(&phi).varying();
      const int n = rows_of(&phi) * (vectors ? parts_ : 1);
      for (int k = 0; k < n; k++) slots.push_back(entry_alloca(b_, vectors ? wide(phi.getType()) : phi.getType(), phi.getName()));
    }
  }

  // The threads of a tile that is not full.
  if (t_.masked) {
    root_.all = false;
    Type* i32 = b_.getInt32Ty();
    Value* count = b_.CreateVectorSplat(lanes_, out_->getArg(kCountArg));
    for (int r = 0; r < rows_; r++) {
      Value* row = r ? b_.CreateICmpSLT(b_.getInt32(r), out_->getArg(kRowCountArg)) : nullptr;
      for (int p = 0; p < parts_; p++) {
        Value* m = b_.CreateICmpSLT(lane_numbers(i32, p, 1), count);
        root_.v.push_back(row ? b_.CreateSelect(row, m, Constant::getNullValue(m->getType())) : m);
      }
    }
  }
  b_.CreateBr(begin_of(plan_.root(), 0));
}

// ---- masks --------------------------------------------------------------------------------------------------------------------------------------------------

Value* Emitter::part_mask(const Mask& m, int row, int part) {
  return m.all ? Constant::getAllOnesValue(wide(b_.getInt1Ty())) : m.v[row * parts_ + part];
}
Value* Emitter::bits_of(Value* v) { return b_.CreateBitCast(v, b_.getIntNTy(lanes_)); }
Value* Emitter::bits(const Mask& m, int row, int part) { return bits_of(part_mask(m, row, part)); }

Value* Emitter::any_in_row(const Mask& m, int row) {
  if (m.all) return b_.getTrue();
  Value* v = m.v[row * parts_];
  for (int p = 1; p < parts_; p++) v = b_.CreateOr(v, m.v[row * parts_ + p]);
  return b_.CreateICmpNE(bits_of(v), b_.getIntN(lanes_, 0));
}
Value* Emitter::any(const Mask& m) {
  if (m.all) return b_.getTrue();
  Value* v = m.v[0];
  for (size_t i = 1; i < m.v.size(); i++) v = b_.CreateOr(v, m.v[i]);
  return b_.CreateICmpNE(bits_of(v), b_.getIntN(lanes_, 0), "any");
}

// Combined with select instead of `and`: threads outside the mask may have computed garbage.
Mask Emitter::both(const Mask& m, Value* cond, bool negate) {
  Mask r;
  r.all = false;
  for (int row = 0; row < rows_; row++) {
    for (int p = 0; p < parts_; p++) {
      Value* c = vec(cond, row, p);
      if (negate) c = b_.CreateNot(c);
      if (!m.all) c = b_.CreateSelect(m.v[row * parts_ + p], c, Constant::getNullValue(c->getType()));
      r.v.push_back(c);
    }
  }
  return r;
}

Mask Emitter::load_mask(ArrayRef<AllocaInst*> slots) {
  Mask& m = loaded_[{b_.GetInsertBlock(), slots[0]}];
  if (m.v.empty()) {
    m.all = false;
    for (AllocaInst* s : slots) m.v.push_back(b_.CreateLoad(s->getAllocatedType(), s));
  }
  return m;
}
void Emitter::store_mask(ArrayRef<AllocaInst*> slots, const Mask& m, bool accumulate) {
  for (int r = 0; r < rows_; r++) {
    for (int p = 0; p < parts_; p++) {
      AllocaInst* s = slots[r * parts_ + p];
      Value* v = part_mask(m, r, p);
      if (accumulate) v = b_.CreateOr(b_.CreateLoad(s->getAllocatedType(), s), v);
      b_.CreateStore(v, s);
    }
  }
}

// Written on the way into the loop, before the loop itself is emitted.
ArrayRef<AllocaInst*> Emitter::live_slots(const Level& level) {
  auto& slots = live_[&level];
  if (slots.empty()) slots = mask_slots("live");
  return slots;
}

Mask Emitter::mask_of(Level& level) {
  if (!level.loop) return root_;
  if (level.divergent) return load_mask(live_slots(level));
  return mask_of(level.loop->getLoopPreheader());
}
Mask Emitter::mask_of(BasicBlock* bb) {
  BasicBlock* l = leader_[bb];
  if (!l) return mask_of(plan_.level_of(bb));
  if (!leader_[l]) return mask_of(plan_.level_of(l));
  return load_mask(mask_slot_[l]);
}

// ---- control flow -------------------------------------------------------------------------------------------------------------------------------------------

BasicBlock* Emitter::begin_of(Level& level, int item) {
  const Item& i = level.items[item];
  BasicBlock* source = i.block ? i.block : i.loop->loop->getHeader();
  BasicBlock*& bb = begin_[source];
  if (!bb) bb = new_block(source->getName());
  return bb;
}

// Continue where the first of the threads are: those that go `to`, or those that wait at `pending` items.
void Emitter::jump(Level& level, ArrayRef<int> pending, ArrayRef<BasicBlock*> to) {
  const Plan::Step s = Plan::step(pending, plan_.targets(level, to));
  if (s.next >= 0 && s.next != level.left()) {
    b_.CreateBr(begin_of(level, s.next));
  } else if (level.divergent) {
    b_.CreateBr(exit_[&level]);
  } else {
    // A loop that all threads leave together: go on behind it.
    if (!level.parent) refuse("internal error: no way out");
    jump(*level.parent, level.parent->items[level.index_in_parent].pending, to);
  }
}

void Emitter::emit_level(Level& level) {
  for (Item& item : level.items) {
    if (item.block) {
      emit_block(item.block);
      continue;
    }
    Level& loop = *item.loop;
    if (loop.divergent) {
      exit_[&loop] = new_block(loop.loop->getHeader()->getName() + ".left");
    }
    emit_level(loop);
    if (loop.divergent) {
      b_.SetInsertPoint(exit_[&loop]);
      jump(level, item.pending, loop.exits);
    }
  }
}

void Emitter::emit_block(BasicBlock* bb) {
  Level& level = plan_.level_of(bb);
  const Item& item = plan_.item_of(bb);
  b_.SetInsertPoint(begin_of(level, item.index));

  // Slots that are filled on the way start empty. This must happen before the guard: the blocks that read them are visited even if this one is skipped.
  for (BasicBlock* x : reset_at_[bb]) {
    if (leader_[x] == x) for (AllocaInst* s : mask_slot_[x]) b_.CreateStore(Constant::getNullValue(s->getAllocatedType()), s);
    for (PHINode& phi : x->phis()) for (AllocaInst* s : phi_slot_[&phi]) b_.CreateStore(UndefValue::get(s->getAllocatedType()), s);
  }

  if (leader_[bb] == bb && guarded_.contains(bb)) {
    BasicBlock *body = new_block(bb->getName() + ".body"), *skip = new_block(bb->getName() + ".skip");
    b_.CreateCondBr(any(mask_of(bb)), body, skip);
    b_.SetInsertPoint(skip);
    jump(level, item.pending, {});
    b_.SetInsertPoint(body);
  }

  for (PHINode& phi : bb->phis()) {
    Rep& rep = rep_[&phi];
    Values& values = shapes_.of(&phi).varying() ? rep.vec : rep.scalar;
    for (AllocaInst* s : phi_slot_[&phi]) values.push_back(b_.CreateLoad(s->getAllocatedType(), s, phi.getName()));
  }
  find_fields(*bb);
  for (Instruction& i : make_range(bb->getFirstNonPHI()->getIterator(), bb->getTerminator()->getIterator())) instruction(i, mask_of(bb));
  terminator(bb);
}

// What has to happen for threads that go from one block to another, apart from going there.
void Emitter::edge(BasicBlock* from, BasicBlock* to, const Mask& mask) {
  // Read all values before writing any: phis of a loop may refer to each other.
  SmallVector<std::pair<AllocaInst*, Value*>, 8> stores;
  for (PHINode& phi : to->phis()) {
    Value* in = phi.getIncomingValueForBlock(from);
    const Shape s = shapes_.of(&phi);
    auto& slots = phi_slot_[&phi];
    // At the header of a loop only the values of threads that stay matter; elsewhere others may have come first.
    const bool blend = s.varying() && !mask.all && !shapes_.loops().isLoopHeader(to);
    for (int r = 0; r < rows_of(&phi); r++) {
      if (!s.varying()) { stores.push_back({slots[r], scalar(in, r)}); continue; }
      for (int p = 0; p < parts_; p++) {
        AllocaInst* slot = slots[r * parts_ + p];
        Value* v = vec(in, r, p);
        if (blend) v = b_.CreateSelect(part_mask(mask, r, p), v, b_.CreateLoad(slot->getAllocatedType(), slot));
        stores.push_back({slot, v});
      }
    }
  }
  for (auto [slot, v] : stores) b_.CreateStore(v, slot);

  if (leader_[to] == to) store_mask(mask_slot_[to], mask, true);
  if (shapes_.loops().isLoopHeader(to)) {
    Level& loop = plan_.level_of(to);
    if (loop.divergent) store_mask(live_slots(loop), mask, false);
  }
}

void Emitter::terminator(BasicBlock* bb) {
  Level& level = plan_.level_of(bb);
  const Item& item = plan_.item_of(bb);
  Instruction* t = bb->getTerminator();
  const Mask mask = mask_of(bb);
  if (isa<ReturnInst>(t)) {
    b_.CreateRet(b_.CreateLoad(b_.getInt32Ty(), result_));
    return;
  }
  auto* br = dyn_cast<BranchInst>(t);
  if (!br) refuse("unexpected terminator");
  BasicBlock* header = level.loop ? level.loop->getHeader() : nullptr;

  // Back to the header for those that stay, if there are any.
  auto next_iteration = [&](const Mask& stay) {
    if (!level.divergent) { b_.CreateBr(begin_of(level, 0)); return; }
    b_.CreateCondBr(any(stay), begin_of(level, 0), exit_[&level]);
  };
  auto go = [&](BasicBlock* to, const Mask& m) {
    edge(bb, to, m);
    if (to == header) next_iteration(m);
    else jump(level, item.pending, to);
  };

  if (br->isUnconditional()) {
    go(br->getSuccessor(0), mask);
  } else if (!shapes_.divergent(bb)) {
    BasicBlock *yes = new_block(bb->getName() + ".yes"), *no = new_block(bb->getName() + ".no");
    auto* copy = b_.CreateCondBr(scalar(br->getCondition(), 0), yes, no);
    copy->copyMetadata(*br, {LLVMContext::MD_prof});
    b_.SetInsertPoint(yes);
    go(br->getSuccessor(0), mask);
    b_.SetInsertPoint(no);
    go(br->getSuccessor(1), mask);
  } else {
    BasicBlock *s0 = br->getSuccessor(0), *s1 = br->getSuccessor(1);
    const Mask m0 = both(mask, br->getCondition(), false), m1 = both(mask, br->getCondition(), true);
    edge(bb, s0, m0);
    edge(bb, s1, m1);
    if (s0 == header || s1 == header) next_iteration(s0 == header ? m0 : m1);
    else jump(level, item.pending, {s0, s1});
  }
}

// ---- values --------------------------------------------------------------------------------------------------------------------------------------------------

Value* Emitter::lane_numbers(Type* t, int part, int64_t stride) {
  SmallVector<Constant*, 64> c;
  for (int l = 0; l < lanes_; l++) c.push_back(ConstantInt::get(t, uint64_t((part * lanes_ + l) * stride), true));
  return ConstantVector::get(c);
}

Value* Emitter::scalar(Value* v, int row) {
  if (isa<Constant>(v)) return v;
  if (const auto* a = dyn_cast<Argument>(v)) return out_->getArg(a->getArgNo() == 0 ? kParamsArg : kSharedArg);
  auto it = rep_.find(v);
  if (it == rep_.end() || it->second.scalar.empty()) missing("scalar", v);
  const Values& s = it->second.scalar;
  if (row >= int(s.size()) && s.size() != 1) missing("scalar of the row", v);
  return s[s.size() == 1 ? 0 : row];
}

Value* Emitter::vec(Value* v, int row, int part) {
  if (auto* c = dyn_cast<Constant>(v)) return b_.CreateVectorSplat(lanes_, c);
  const Shape s = shapes_.of(v);
  if (s.varying()) {
    auto it = rep_.find(v);
    const int at = (s.rows ? row : 0) * parts_ + part;
    if (it == rep_.end() || at >= int(it->second.vec.size()) || !it->second.vec[at]) missing("vector", v);
    return it->second.vec[at];
  }
  Value*& made = made_[{b_.GetInsertBlock(), v, s.rows ? row : 0, s.kind == Shape::Strided ? part : 0}];
  if (made) return made;
  Value* base = scalar(v, row);
  if (s.kind == Shape::Uniform) return made = b_.CreateVectorSplat(lanes_, base);
  if (base->getType()->isPointerTy()) return made = b_.CreateGEP(b_.getInt8Ty(), base, lane_numbers(b_.getInt64Ty(), part, s.stride));
  return made = b_.CreateAdd(b_.CreateVectorSplat(lanes_, base), lane_numbers(base->getType(), part, s.stride));
}

Value* Emitter::element(Value* v, int row, int part, Value* lane) {
  if (shapes_.of(v).kind == Shape::Uniform) return scalar(v, row);
  return b_.CreateExtractElement(vec(v, row, part), lane);
}

void Emitter::set_scalar(const Instruction& i, function_ref<Value*(int)> make) {
  Rep& rep = rep_[&i];
  Values made;
  for (int r = 0; r < rows_of(&i); r++) made.push_back(make(r));
  rep.scalar = std::move(made);
}
void Emitter::set_vec(const Instruction& i, function_ref<Value*(int, int)> make) {
  Values made;
  for (int r = 0; r < rows_of(&i); r++) for (int p = 0; p < parts_; p++) made.push_back(make(r, p));
  rep_[&i].vec = std::move(made);
}

std::vector<Emitter::Rep> Emitter::for_each_thread(const Mask& m, ArrayRef<Value*> operands, ArrayRef<Type*> results, ThreadBody body) {
  std::vector<Rep> out(results.size());
  SmallVector<Value*, 4> operand(operands.size()), result(results.size());
  if (t_.threads() == 1) {
    for (size_t k = 0; k < operands.size(); k++) operand[k] = scalar(operands[k], 0);
    body(operand, result);
    for (size_t k = 0; k < results.size(); k++) out[k].scalar = {result[k]};
    return out;
  }
  // One loop for the whole tile. Vectors go through memory, where a thread can be addressed by its number.
  const int registers = rows_ * parts_;
  Type *i32 = b_.getInt32Ty(), *i64 = b_.getInt64Ty(), *set = b_.getIntNTy(lanes_);
  auto in_memory = [](Type* t) { return t->isIntegerTy(1) ? Type::getInt8Ty(t->getContext()) : t; };
  auto array = [&](Type* t, const char* name) { return entry_alloca(b_, ArrayType::get(in_memory(t), uint64_t(registers * lanes_)), name, 64); };
  auto part_of = [&](AllocaInst* a, Type* t, int n) { return b_.CreateConstInBoundsGEP1_64(in_memory(t), a, uint64_t(n * lanes_)); };

  SmallVector<AllocaInst*, 4> spilled(operands.size()), collected;
  for (size_t k = 0; k < operands.size(); k++) {
    Value* v = operands[k];
    const Shape s = shapes_.of(v);
    if (s.kind == Shape::Uniform && !s.rows) { operand[k] = scalar(v, 0); continue; }
    spilled[k] = array(v->getType(), "operand");
    for (int r = 0; r < rows_; r++) {
      for (int p = 0; p < parts_; p++) {
        Value* x = vec(v, r, p);
        if (v->getType()->isIntegerTy(1)) x = b_.CreateZExt(x, wide(b_.getInt8Ty()));
        b_.CreateStore(x, part_of(spilled[k], v->getType(), r * parts_ + p));
      }
    }
  }
  for (Type* t : results) {
    collected.push_back(array(t, "result"));
    for (int n = 0; n < registers; n++) b_.CreateStore(Constant::getNullValue(wide(in_memory(t))), part_of(collected.back(), t, n));
  }
  AllocaInst* sets = entry_alloca(b_, ArrayType::get(set, uint64_t(registers)), "active");
  for (int r = 0; r < rows_; r++) for (int p = 0; p < parts_; p++) b_.CreateStore(bits(m, r, p), b_.CreateConstInBoundsGEP1_64(set, sets, uint64_t(r * parts_ + p)));

  for_range(b_, b_.getInt32(0), b_.getInt32(uint32_t(registers)), b_.getInt32(1), "register", [&](Value* n) {
    Value* all = b_.CreateLoad(set, b_.CreateInBoundsGEP(set, sets, b_.CreateZExt(n, i64)));
    BasicBlock *before = b_.GetInsertBlock(), *loop = new_block("thread"), *done = new_block("threads.end");
    b_.CreateCondBr(b_.CreateICmpNE(all, ConstantInt::get(set, 0)), loop, done);
    b_.SetInsertPoint(loop);
    PHINode* rest = b_.CreatePHI(set, 2, "rest");
    rest->addIncoming(all, before);
    Value* lane = b_.CreateZExtOrTrunc(b_.CreateBinaryIntrinsic(Intrinsic::cttz, rest, b_.getTrue()), i32);
    Value* thread = b_.CreateZExt(b_.CreateAdd(b_.CreateMul(n, b_.getInt32(uint32_t(lanes_))), lane), i64, "thread");
    for (size_t k = 0; k < operands.size(); k++) {
      Type* t = operands[k]->getType();
      if (!spilled[k]) continue;
      operand[k] = b_.CreateLoad(in_memory(t), b_.CreateInBoundsGEP(in_memory(t), spilled[k], thread));
      if (t->isIntegerTy(1)) operand[k] = b_.CreateTrunc(operand[k], t);
    }
    body(operand, result);
    for (size_t k = 0; k < results.size(); k++) {
      Value* v = results[k]->isIntegerTy(1) ? b_.CreateZExt(result[k], b_.getInt8Ty()) : result[k];
      b_.CreateStore(v, b_.CreateInBoundsGEP(in_memory(results[k]), collected[k], thread));
    }
    Value* next = b_.CreateAnd(rest, b_.CreateSub(rest, ConstantInt::get(set, 1)));
    rest->addIncoming(next, b_.GetInsertBlock());
    b_.CreateCondBr(b_.CreateICmpNE(next, ConstantInt::get(set, 0)), loop, done);
    b_.SetInsertPoint(done);
  });

  for (size_t k = 0; k < results.size(); k++) {
    for (int n = 0; n < registers; n++) {
      Value* v = b_.CreateLoad(wide(in_memory(results[k])), part_of(collected[k], results[k], n));
      if (results[k]->isIntegerTy(1)) v = b_.CreateICmpNE(v, Constant::getNullValue(v->getType()));
      out[k].vec.push_back(v);
    }
  }
  return out;
}

}  // namespace gw::vec
