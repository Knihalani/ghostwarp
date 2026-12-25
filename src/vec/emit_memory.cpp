// emit_memory.cpp - loads, stores and atomics. See emitter.h.
//
// No byte is touched that the program does not touch: a thread outside the mask never causes an access, not even a load.
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>

#include "base/abi.h"
#include "vec/emitter.h"

using namespace llvm;

namespace gw::vec {

// For scalar accesses that nobody may want: a harmless address instead of a branch.
Value* Emitter::only_if(Value* cond, Value* address) { return b_.CreateSelect(cond, address, dummy_); }

// Threads of any row that need part `part` of something all rows share.
Value* Emitter::any_row(const Mask& m, int part) {
  Value* v = m.v[part];
  for (int r = 1; r < rows_; r++) v = b_.CreateOr(v, m.v[r * parts_ + part]);
  return v;
}

// Gathers take a scalar base and 32-bit indices scaled by 1, 2, 4 or 8, twice as many per instruction as 64-bit addresses. The kernel computes
// root + (sext(i) * 4 + uniform terms) in bytes: bring that into the form that instruction selection recognises.
Value* Emitter::scattered(Value* address, int row, int part) {
  auto* gep = dyn_cast<GetElementPtrInst>(address);
  if (!gep || gep->getNumIndices() != 1 || !gep->getSourceElementType()->isIntegerTy(8) || shapes_.of(gep->getPointerOperand()).kind != Shape::Uniform) {
    return vec(address, row, part);
  }
  // The offset as a sum with one term that varies.
  SmallVector<Value*, 4> same;
  Value* term = gep->getOperand(1);
  while (true) {
    auto* add = dyn_cast<BinaryOperator>(term);
    if (!add || add->getOpcode() != Instruction::Add) break;
    const int k = shapes_.of(add->getOperand(0)).kind == Shape::Uniform ? 0 : 1;
    if (shapes_.of(add->getOperand(k)).kind != Shape::Uniform) break;
    same.push_back(add->getOperand(k));
    term = add->getOperand(1 - k);
  }
  unsigned bytes = 1;
  if (auto* o = dyn_cast<BinaryOperator>(term)) {
    const auto* c = dyn_cast<ConstantInt>(o->getOperand(1));
    const uint64_t scale = !c || c->getValue().ugt(8) ? 0 : o->getOpcode() == Instruction::Shl ? 1ull << c->getZExtValue() : o->getOpcode() == Instruction::Mul ? c->getZExtValue() : 0;
    if (scale == 2 || scale == 4 || scale == 8) bytes = unsigned(scale), term = o->getOperand(0);
  }
  if (!shapes_.of(term).varying()) return vec(address, row, part);
  Value* index = nullptr;
  if (auto* s = dyn_cast<SExtInst>(term); s && s->getSrcTy()->isIntegerTy(32) && shapes_.of(s->getOperand(0)).varying()) {
    index = b_.CreateSExt(vec(s->getOperand(0), row, part), wide(b_.getInt64Ty()));
  } else {
    index = vec(term, row, part);
  }
  Value* base = scalar(gep->getPointerOperand(), row);
  for (Value* v : same) base = b_.CreateGEP(b_.getInt8Ty(), base, scalar(v, row));
  return b_.CreateGEP(b_.getIntNTy(8 * bytes), base, index);
}

// Addresses for accesses lane by lane: without branches, threads outside the mask use the dummy.
Value* Emitter::one_by_one(Value* address, Value* who, int row, int part) {
  Value* v = vec(address, row, part);
  return who ? b_.CreateSelect(who, v, b_.CreateVectorSplat(lanes_, dummy_)) : v;
}

void Emitter::load(LoadInst& l, const Mask& m) {
  Value* address = l.getPointerOperand();
  Type* t = l.getType();
  if (!t->isIntegerTy() && !t->isFloatingPointTy() && !t->isPointerTy()) refuse("load of an aggregate");
  const Shape at = shapes_.of(address);
  const int64_t size = dl_.getTypeStoreSize(t);
  const bool shared_by_rows = !at.rows && rows_ > 1;
  auto mark = [&](Instruction* i) {
    i->copyMetadata(l, {LLVMContext::MD_alias_scope, LLVMContext::MD_noalias, LLVMContext::MD_invariant_load});
    return i;
  };

  if (at.kind == Shape::Uniform) {
    return set_scalar(l, [&](int r) -> Value* {
      Value* p = scalar(address, r);
      if (at.rows && !m.all) p = only_if(any_in_row(m, r), p);
      auto* copy = b_.CreateAlignedLoad(t, p, l.getAlign(), l.isVolatile(), l.getName());
      if (!at.rows || m.all) mark(copy);  // the dummy is neither invariant nor part of the buffer
      return copy;
    });
  }
  auto mask = [&](int r, int p) { return m.all ? nullptr : shared_by_rows ? any_row(m, p) : part_mask(m, r, p); };
  Type* vt = wide(t);
  Constant* nothing = Constant::getNullValue(vt);
  if (at.kind == Shape::Strided && (at.stride == size || at.stride == -size)) {
    const bool down = at.stride < 0;
    return set_vec(l, [&](int r, int p) -> Value* {
      const int64_t first = down ? -(int64_t(p) * lanes_ + lanes_ - 1) * size : int64_t(p) * lanes_ * size;
      // The next tiles of the row read on from here, unless this is inside a loop of the kernel.
      if (options_.prefetch_bytes && !down && !shapes_.loops().getLoopFor(l.getParent())) {
        Value* ahead = b_.CreateConstGEP1_64(b_.getInt8Ty(), scalar(address, r), uint64_t(first) + options_.prefetch_bytes);
        b_.CreateIntrinsic(Intrinsic::prefetch, {b_.getPtrTy()}, {ahead, b_.getInt32(0), b_.getInt32(3), b_.getInt32(1)});
      }
      Value* from = first ? b_.CreateConstGEP1_64(b_.getInt8Ty(), scalar(address, r), uint64_t(first)) : scalar(address, r);
      Value* who = mask(r, p);
      if (who && down) who = b_.CreateVectorReverse(who);
      Instruction* v = who ? cast<Instruction>(b_.CreateMaskedLoad(vt, from, l.getAlign(), who, nothing))
                           : cast<Instruction>(b_.CreateAlignedLoad(vt, from, l.getAlign()));
      mark(v);
      return down ? b_.CreateVectorReverse(v) : v;
    });
  }
  set_vec(l, [&](int r, int p) -> Value* {
    Value* who = mask(r, p);
    if (size < 4) {  // there is no such instruction
      Value *from = one_by_one(address, who, r, p), *v = PoisonValue::get(vt);
      for (uint64_t k = 0; k < uint64_t(lanes_); k++) v = b_.CreateInsertElement(v, b_.CreateAlignedLoad(t, b_.CreateExtractElement(from, k), l.getAlign()), k);
      return v;
    }
    return mark(b_.CreateMaskedGather(vt, scattered(address, r, p), l.getAlign(), who ? who : part_mask(m, r, p), nothing));
  });
}

Value* Emitter::last_active(const Mask& m, Value* v) { return last_active(m, v, 0, rows_); }
Value* Emitter::last_active(const Mask& m, Value* v, int row, int end) {
  if (t_.threads() == 1) return scalar(v, 0);
  const Shape s = shapes_.of(v);
  if (s.uniform()) return scalar(v, 0);
  if (m.all) return element(v, end - 1, parts_ - 1, b_.getInt32(lanes_ - 1));
  Value* last = nullptr;
  for (int r = row; r < end; r++) {
    for (int p = 0; p < parts_; p++) {
      Value* who = bits(m, r, p);
      Value* lane = b_.CreateSub(b_.getIntN(lanes_, lanes_ - 1), b_.CreateBinaryIntrinsic(Intrinsic::ctlz, who, b_.getFalse()));
      lane = b_.CreateAnd(lane, lanes_ - 1);  // nobody is there: any lane
      Value* x = element(v, r, p, lane);
      last = last ? b_.CreateSelect(b_.CreateICmpNE(who, b_.getIntN(lanes_, 0)), x, last) : x;
    }
  }
  return last;
}

bool Emitter::is_global(const Value* address) const {
  const Value* root = getUnderlyingObject(address, 0);
  if (root == f_.getArg(1)) return false;
  const auto* i = dyn_cast<Instruction>(root);
  return !(i && tile_op(*i).op == TileOp::Private);
}

void Emitter::store(StoreInst& s, const Mask& m) {
  Value *address = s.getPointerOperand(), *value = s.getValueOperand();
  Type* t = value->getType();
  if (!t->isIntegerTy() && !t->isFloatingPointTy() && !t->isPointerTy()) refuse("store of an aggregate");
  if (options_.log && is_global(address)) return log_store(s, m);
  const Shape at = shapes_.of(address);
  const int64_t size = dl_.getTypeStoreSize(t);
  auto mark = [&](Instruction* i) { i->copyMetadata(s, {LLVMContext::MD_alias_scope, LLVMContext::MD_noalias}); };

  if (at.kind == Shape::Uniform) {
    // All write the same place: the highest thread wins.
    if (!at.rows) {
      mark(b_.CreateAlignedStore(last_active(m, value), scalar(address, 0), s.getAlign(), s.isVolatile()));
      return;
    }
    for (int r = 0; r < rows_; r++) {
      Mask row = m;
      if (!m.all) for (int k = 0; k < rows_ * parts_; k++) if (k / parts_ != r) row.v[k] = Constant::getNullValue(m.v[k]->getType());
      Value* v = m.all ? element(value, r, parts_ - 1, b_.getInt32(lanes_ - 1)) : last_active(row, value);
      if (m.all) mark(b_.CreateAlignedStore(v, scalar(address, r), s.getAlign()));
      else b_.CreateAlignedStore(v, only_if(any_in_row(m, r), scalar(address, r)), s.getAlign());
    }
    return;
  }
  const bool dense = at.kind == Shape::Strided && (at.stride == size || at.stride == -size), down = at.stride < 0;
  if (options_.nt && dense && !down && m.all && lanes_ * size == 64 && s.isSimple() && is_global(address)) return stream(s);
  for (int r = 0; r < rows_; r++) {
    for (int p = 0; p < parts_; p++) {
      Value* v = vec(value, r, p);
      if (!dense && (size < 4 || !options_.avx512)) {
        Value* to = one_by_one(address, m.all ? nullptr : part_mask(m, r, p), r, p);
        for (uint64_t k = 0; k < uint64_t(lanes_); k++) b_.CreateAlignedStore(b_.CreateExtractElement(v, k), b_.CreateExtractElement(to, k), s.getAlign());
        continue;
      }
      if (!dense) {  // in ascending order of lanes, as the instruction guarantees
        mark(b_.CreateMaskedScatter(v, scattered(address, r, p), s.getAlign(), part_mask(m, r, p)));
        continue;
      }
      const int64_t first = down ? -(int64_t(p) * lanes_ + lanes_ - 1) * size : int64_t(p) * lanes_ * size;
      Value* to = first ? b_.CreateConstGEP1_64(b_.getInt8Ty(), scalar(address, r), uint64_t(first)) : scalar(address, r);
      if (down) v = b_.CreateVectorReverse(v);
      if (m.all) {
        mark(b_.CreateAlignedStore(v, to, s.getAlign()));
      } else {
        Value* who = part_mask(m, r, p);
        mark(b_.CreateMaskedStore(v, to, s.getAlign(), down ? b_.CreateVectorReverse(who) : who));
      }
    }
  }
}

// Whole cache lines go past the caches if the launch wants that and the address is aligned.
void Emitter::stream(StoreInst& s) {
  Type* i32 = b_.getInt32Ty();
  Value* flags = load_invariant(b_, i32, out_->getArg(kLaunchArg), offsetof(GwLaunch, flags), "flags");
  Value* wanted = b_.CreateICmpNE(b_.CreateAnd(flags, uint32_t(GW_LAUNCH_NT_STORES)), b_.getInt32(0));
  for (int r = 0; r < rows_; r++) {
    Value* to = scalar(s.getPointerOperand(), r);
    Values part;
    for (int p = 0; p < parts_; p++) part.push_back(vec(s.getValueOperand(), r, p));
    auto store = [&](bool past_caches) {
      for (int p = 0; p < parts_; p++) {
        auto* i = b_.CreateAlignedStore(part[p], b_.CreateConstGEP1_64(b_.getInt8Ty(), to, uint64_t(p) * 64), past_caches ? Align(64) : s.getAlign());
        if (past_caches) i->setMetadata(LLVMContext::MD_nontemporal, MDNode::get(b_.getContext(), ConstantAsMetadata::get(b_.getInt32(1))));
        else i->copyMetadata(s, {LLVMContext::MD_alias_scope, LLVMContext::MD_noalias});
      }
    };
    Value* aligned = b_.CreateICmpEQ(b_.CreateAnd(b_.CreatePtrToInt(to, b_.getInt64Ty()), 63), b_.getInt64(0));
    if_else(b_, b_.CreateAnd(wanted, aligned), [&] { store(true); }, [&] { store(false); });
  }
}

// Appends {address, size, block, bytes} to WorkerCtx::log.
void Emitter::log_store(StoreInst& s, const Mask& m) {
  Type *i32 = b_.getInt32Ty(), *i64 = b_.getInt64Ty(), *ptr = b_.getPtrTy();
  Value* log = b_.CreateLoad(ptr, b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), out_->getArg(kWorkerArg), offsetof(WorkerCtx, log)));
  auto field = [&](Value* base, uint64_t offset) { return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), base, offset); };
  Value* records = b_.CreateLoad(ptr, field(log, offsetof(StoreLog, rec)));
  Value* capacity = b_.CreateLoad(i64, field(log, offsetof(StoreLog, cap)));
  Value* block = b_.CreateLoad(i32, field(out_->getArg(kAuxArg), offsetof(BlockHeader, relative_block)));
  using Record = StoreLog::Rec;
  for_each_thread(m, {s.getPointerOperand(), s.getValueOperand()}, {}, [&](ArrayRef<Value*> o, MutableArrayRef<Value*>) {
    Value *address = o[0], *value = o[1];
    Value* n = b_.CreateLoad(i64, field(log, offsetof(StoreLog, n)));
    if_then(b_, b_.CreateICmpULT(n, capacity), [&] {
      Value* rec = b_.CreateGEP(b_.getInt8Ty(), records, b_.CreateMul(n, b_.getInt64(sizeof(Record))));
      b_.CreateStore(b_.CreatePtrToInt(address, i64), field(rec, offsetof(Record, addr)));
      b_.CreateStore(b_.getInt32(dl_.getTypeStoreSize(value->getType())), field(rec, offsetof(Record, size)));
      b_.CreateStore(block, field(rec, offsetof(Record, block)));
      b_.CreateStore(value, field(rec, offsetof(Record, bytes)));
    });
    b_.CreateStore(b_.CreateAdd(n, b_.getInt64(1)), field(log, offsetof(StoreLog, n)));
  });
}

// ---- atomics ------------------------------------------------------------------------------------------------------------------------------------------------

// The operation of one thread. A block runs on one OS thread, so atomics of block scope need no lock.
Value* Emitter::one_atomic(Instruction& i, ArrayRef<Value*> o) {
  const auto block_scope = b_.getContext().getOrInsertSyncScopeID("gw.cta");
  if (auto* a = dyn_cast<AtomicRMWInst>(&i)) {
    if (a->getSyncScopeID() != block_scope) {
      const AtomicOrdering order = a->getOrdering();
      return b_.CreateAtomicRMW(a->getOperation(), o[0], o[1], a->getAlign(), order, SyncScope::System);
    }
    Value* old = b_.CreateAlignedLoad(a->getType(), o[0], a->getAlign());
    b_.CreateAlignedStore(apply_atomic(b_, a->getOperation(), old, o[1]), o[0], a->getAlign());
    return old;
  }
  auto& c = cast<AtomicCmpXchgInst>(i);
  if (c.getSyncScopeID() != block_scope) {
    return b_.CreateAtomicCmpXchg(o[0], o[1], o[2], c.getAlign(), c.getSuccessOrdering(), c.getFailureOrdering(), SyncScope::System);
  }
  Value* old = b_.CreateAlignedLoad(o[1]->getType(), o[0], c.getAlign());
  Value* same = b_.CreateICmpEQ(old, o[1]);
  b_.CreateAlignedStore(b_.CreateSelect(same, o[2], old), o[0], c.getAlign());
  return b_.CreateInsertValue(b_.CreateInsertValue(PoisonValue::get(c.getType()), old, 0), same, 1);
}

// All threads of a row or of the tile update the same place and none looks at the result: one update with the combined operand.
bool Emitter::combined_atomic(AtomicRMWInst& a, const Mask& m) {
  const Shape at = shapes_.of(a.getPointerOperand());
  if (!a.use_empty() || at.kind != Shape::Uniform || t_.threads() == 1) return false;
  using Op = AtomicRMWInst;
  Intrinsic::ID reduce;
  Type* t = a.getType();
  Value* v = a.getValOperand();
  switch (a.getOperation()) {
    case Op::Add: case Op::Sub: reduce = Intrinsic::vector_reduce_add; break;
    case Op::Or: reduce = Intrinsic::vector_reduce_or; break;
    case Op::Xor: reduce = Intrinsic::vector_reduce_xor; break;
    case Op::And: reduce = Intrinsic::vector_reduce_and; break;
    case Op::UMax: reduce = Intrinsic::vector_reduce_umax; break;
    case Op::UMin: reduce = Intrinsic::vector_reduce_umin; break;
    case Op::Max: reduce = Intrinsic::vector_reduce_smax; break;
    case Op::Min: reduce = Intrinsic::vector_reduce_smin; break;
    case Op::FAdd:
      if (!(options_.contract & GW_CONTRACT_REASSOC)) return false;
      if (options_.used_contract) *options_.used_contract |= GW_CONTRACT_REASSOC;
      reduce = Intrinsic::vector_reduce_fadd;
      break;
    default: return false;
  }
  Constant* neutral = neutral_operand(a.getOperation(), t);
  // The combination of two operands; subtractions are combined by adding.
  auto combine = [&](Value* x, Value* y) { return apply_atomic(b_, a.getOperation() == Op::Sub ? Op::Add : a.getOperation(), x, y); };
  auto row_total = [&](int r) {
    Value* sum = nullptr;
    for (int p = 0; p < parts_; p++) {
      Value* x = b_.CreateSelect(part_mask(m, r, p), vec(v, r, p), b_.CreateVectorSplat(lanes_, neutral));
      sum = sum ? combine(sum, x) : x;
    }
    if (reduce != Intrinsic::vector_reduce_fadd) return static_cast<Value*>(b_.CreateUnaryIntrinsic(reduce, sum));
    CallInst* c = b_.CreateFAddReduce(neutral, sum);
    c->setHasAllowReassoc(true);
    return static_cast<Value*>(c);
  };
  if (at.rows) {
    for (int r = 0; r < rows_; r++) {
      if_then(b_, any_in_row(m, r), [&] { one_atomic(a, {scalar(a.getPointerOperand(), r), row_total(r)}); });
    }
    return true;
  }
  Value* total = row_total(0);
  for (int r = 1; r < rows_; r++) total = combine(total, row_total(r));
  one_atomic(a, {scalar(a.getPointerOperand(), 0), total});  // the block is guarded: somebody is there
  return true;
}

// index = atomicAdd(&counter, n), with one counter for a row or for the tile: one update for all, from which every thread takes its part. The threads get what
// they would get if they came in ascending order.
bool Emitter::counted_atomic(AtomicRMWInst& a, const Mask& m) {
  const Shape at = shapes_.of(a.getPointerOperand());
  const bool add = a.getOperation() == AtomicRMWInst::Add;
  if ((!add && a.getOperation() != AtomicRMWInst::Sub) || at.kind != Shape::Uniform || t_.threads() == 1) return false;
  Type* t = a.getType();
  Constant* none = Constant::getNullValue(wide(t));
  Values before;  // what the threads in front of each thread add
  Value* total = ConstantInt::get(t, 0);
  Values old;
  for (int r = 0; r < rows_; r++) {
    if (at.rows) total = ConstantInt::get(t, 0);
    for (int p = 0; p < parts_; p++) {
      Value* n = vec(a.getValOperand(), r, p);
      if (!m.all) n = b_.CreateSelect(part_mask(m, r, p), n, none);
      Value* sum = n;  // of the lane and all before it
      for (int step = 1; step < lanes_; step *= 2) {
        SmallVector<int, 32> up;
        for (int l = 0; l < lanes_; l++) up.push_back(l < step ? l : lanes_ + l - step);
        sum = b_.CreateAdd(sum, b_.CreateShuffleVector(none, sum, up));
      }
      before.push_back(b_.CreateAdd(b_.CreateSub(sum, n), b_.CreateVectorSplat(lanes_, total)));
      total = b_.CreateAdd(total, b_.CreateExtractElement(sum, uint64_t(lanes_ - 1)));
    }
    if (at.rows) {
      AllocaInst* slot = entry_alloca(b_, t, "old");
      b_.CreateStore(ConstantInt::get(t, 0), slot);
      if_then(b_, any_in_row(m, r), [&] { b_.CreateStore(one_atomic(a, {scalar(a.getPointerOperand(), r), total}), slot); });
      old.push_back(b_.CreateLoad(t, slot));
    }
  }
  if (!at.rows) old.push_back(one_atomic(a, {scalar(a.getPointerOperand(), 0), total}));  // the block is guarded: somebody is there
  set_vec(a, [&](int r, int p) {
    Value *start = b_.CreateVectorSplat(lanes_, old[at.rows ? r : 0]), *mine = before[r * parts_ + p];
    return add ? b_.CreateAdd(start, mine) : b_.CreateSub(start, mine);
  });
  return true;
}

void Emitter::atomic(Instruction& i, const Mask& m) {
  auto* rmw = dyn_cast<AtomicRMWInst>(&i);
  if (options_.log && is_global(i.getOperand(0))) refuse("atomics while logging stores");
  if (rmw && (combined_atomic(*rmw, m) || counted_atomic(*rmw, m))) return;
  if (goes_through_cache(i, options_.combine)) {
    if (options_.used_contract && options_.combine->op == AtomicRMWInst::FAdd) *options_.used_contract |= GW_CONTRACT_REASSOC;
    Value *cache = out_->getArg(kAuxArg), *mask = load_combine_mask(b_, cache);
    for_each_thread(m, {rmw->getPointerOperand(), rmw->getValOperand()}, {}, [&](ArrayRef<Value*> o, MutableArrayRef<Value*>) {
      Value* v = rmw->getOperation() == AtomicRMWInst::Sub ? b_.CreateNeg(o[1]) : o[1];
      combine_atomic(b_, *options_.combine, cache, mask, b_.CreatePtrToInt(o[0], b_.getInt64Ty()), v);
    });
    return;
  }
  auto* st = dyn_cast<StructType>(i.getType());  // of a compare and exchange: the old value, and whether it was the expected one
  SmallVector<Type*, 2> results;
  if (!i.use_empty()) {
    if (st) results.append(st->element_begin(), st->element_end());
    else results.push_back(i.getType());
  }
  SmallVector<Value*, 3> operands(i.op_begin(), i.op_end());
  const std::vector<Rep> old = for_each_thread(m, operands, results, [&](ArrayRef<Value*> o, MutableArrayRef<Value*> result) {
    Value* v = one_atomic(i, o);
    for (unsigned k = 0; k < result.size(); k++) result[k] = st ? b_.CreateExtractValue(v, k) : v;
  });
  for (unsigned k = 0; k < old.size(); k++) (st ? field_[{&i, k}] : rep_[&i]) = old[k];
}

}  // namespace gw::vec
