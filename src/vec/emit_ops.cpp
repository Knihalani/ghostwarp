// emit_ops.cpp - arithmetic, calls and the operations on whole tiles. See emitter.h.
#include <llvm/Analysis/VectorUtils.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>

#include "mathlib/mathlib.h"
#include "vec/emitter.h"
#include "vec/prepare.h"

using namespace llvm;

namespace gw::vec {

using ir::Intr;

// A copy of the instruction on the values of lane 0. Flags such as nsw go: they hold only for threads that execute the instruction, and lane 0 may not be one.
Value* Emitter::clone_scalar(Instruction& i, int row) {
  Instruction* c = i.clone();
  for (Use& u : c->operands()) if (!isa<Function>(u)) u.set(scalar(u, row));
  c->dropPoisonGeneratingFlagsAndMetadata();
  for (unsigned kind : {LLVMContext::MD_alias_scope, LLVMContext::MD_noalias}) {
    if (isa<LoadInst>(c) || isa<StoreInst>(c)) c->setMetadata(kind, i.getMetadata(kind));
  }
  b_.Insert(c, i.getType()->isVoidTy() ? "" : i.getName());
  return c;
}

// See extend_from() in shape.h.
Value* Emitter::extend_strided(Instruction& i, int row) {
  const int64_t stride = shapes_.of(&i).stride;
  auto op = cast<CastInst>(i).getOpcode();
  Value* x = scalar(i.getOperand(0), row);
  if (extend_from(i, stride) == ExtendFrom::FirstLane) return b_.CreateCast(op, x, i.getType());
  const int64_t last = (t_.width() - 1) * stride;
  Value* end = b_.CreateAdd(x, ConstantInt::get(x->getType(), uint64_t(last), true));
  return b_.CreateSub(b_.CreateCast(op, end, i.getType()), ConstantInt::get(i.getType(), uint64_t(last), true));
}

void Emitter::instruction(Instruction& i, const Mask& m) {
  if (auto it = fields_.find(&i); it != fields_.end()) {
    const FieldGroup& g = *it->second;
    if (g.is_load && &i == g.member.front()) load_fields(g, m);
    if (!g.is_load && &i == g.member.back()) store_fields(g, m);
    return;
  }
  if (auto* l = dyn_cast<LoadInst>(&i)) return load(*l, m);
  if (auto* s = dyn_cast<StoreInst>(&i)) return store(*s, m);
  if (isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i)) return atomic(i, m);
  if (auto* c = dyn_cast<CallInst>(&i)) return call(*c, m);
  if (auto* f = dyn_cast<FenceInst>(&i)) {
    // Inside a block one OS thread runs everything: only the compiler has to keep the order.
    const bool block_scope = f->getSyncScopeID() == b_.getContext().getOrInsertSyncScopeID("gw.cta");
    b_.CreateFence(f->getOrdering() == AtomicOrdering::Monotonic ? AtomicOrdering::AcquireRelease : f->getOrdering(),
                   block_scope ? SyncScope::SingleThread : SyncScope::System);
    return;
  }
  if (auto* e = dyn_cast<ExtractValueInst>(&i)) {
    auto it = field_.find({e->getAggregateOperand(), e->getIndices()[0]});
    if (it == field_.end()) refuse("aggregate value in a register");
    rep_[&i] = it->second;
    return;
  }
  if (isa<AllocaInst>(i)) refuse("internal error: private array left");
  if (i.getType()->isStructTy()) refuse("aggregate value in a register");

  const Shape s = shapes_.of(&i);
  if (!s.varying()) {
    const bool ext = s.kind == Shape::Strided && (isa<SExtInst>(i) || isa<ZExtInst>(i));
    set_scalar(i, [&](int r) { return ext ? extend_strided(i, r) : i.isIntDivRem() && !m.all ? divide_scalar(i, r) : clone_scalar(i, r); });
  } else if (i.isIntDivRem()) {
    set_vec(i, [&](int r, int p) { return divide(i, m, r, p); });
  } else {
    set_vec(i, [&](int r, int p) { return vector_op(i, r, p); });
  }
}

Value* Emitter::vector_op(Instruction& i, int row, int part) {
  auto op = [&](unsigned n) { return vec(i.getOperand(n), row, part); };
  if (auto* o = dyn_cast<BinaryOperator>(&i)) return b_.CreateBinOp(o->getOpcode(), op(0), op(1));
  if (auto* o = dyn_cast<UnaryOperator>(&i)) return b_.CreateUnOp(o->getOpcode(), op(0));
  if (auto* o = dyn_cast<CastInst>(&i)) return b_.CreateCast(o->getOpcode(), op(0), wide(o->getType()));
  if (auto* o = dyn_cast<CmpInst>(&i)) return b_.CreateCmp(o->getPredicate(), op(0), op(1));
  if (isa<FreezeInst>(i)) return b_.CreateFreeze(op(0));
  if (isa<SelectInst>(i)) {
    // A condition that all lanes share stays scalar.
    Value* c = shapes_.of(i.getOperand(0)).kind == Shape::Uniform ? scalar(i.getOperand(0), row) : op(0);
    return b_.CreateSelect(c, op(1), op(2));
  }
  if (auto* g = dyn_cast<GetElementPtrInst>(&i)) {
    // Keep the base scalar and the element size visible: gathers then use base + index * scale.
    Value* p = g->getPointerOperand();
    Value* base = shapes_.of(p).kind == Shape::Uniform ? scalar(p, row) : vec(p, row, part);
    SmallVector<Value*, 4> indices;
    bool vector = base->getType()->isVectorTy();
    for (Value* x : g->indices()) {
      const bool keep = isa<Constant>(x) || shapes_.of(x).kind == Shape::Uniform;
      indices.push_back(keep ? scalar(x, row) : vec(x, row, part));
      vector |= !keep;
    }
    Value* v = b_.CreateGEP(g->getSourceElementType(), base, indices);
    return vector ? v : b_.CreateVectorSplat(lanes_, v);
  }
  refuse(std::string("instruction ") + i.getOpcodeName());
}

// The divisor may be zero in lanes that do not take part, and x86 traps. 32-bit quotients are exact in double precision: the distance of a quotient that is
// no integer to the next integer is at least 2^-32 of its size.
Value* Emitter::divide(Instruction& i, const Mask& m, int row, int part) {
  Value *x = vec(i.getOperand(0), row, part), *y = vec(i.getOperand(1), row, part);
  Type* t = i.getType();
  const auto opcode = cast<BinaryOperator>(i).getOpcode();
  const bool is_signed = opcode == Instruction::SDiv || opcode == Instruction::SRem;
  const bool rem = opcode == Instruction::SRem || opcode == Instruction::URem;
  if (const auto* c = dyn_cast<ConstantInt>(i.getOperand(1)); c && !c->isZero() && !c->isMinusOne()) return b_.CreateBinOp(opcode, x, y);
  Value* one = ConstantInt::get(y->getType(), 1);
  if (!m.all) {
    // LLVM 18 takes `x / select(mask, <0, 3, 6>, 1)` for `x / 1`: with the first arm the whole vector would be undefined, it says, although the mask never picks that
    // zero. So no zero gets that far. (Not a matter for the quotients in double precision below.)
    if (t->getIntegerBitWidth() > 32) y = b_.CreateSelect(b_.CreateICmpEQ(y, Constant::getNullValue(y->getType())), one, y);
    y = b_.CreateSelect(part_mask(m, row, part), y, one);
  }
  if (t->getIntegerBitWidth() > 32) return b_.CreateBinOp(opcode, x, y);
  Type *fp = wide(b_.getDoubleTy()), *wide_t = wide(t);
  Value *fx = is_signed ? b_.CreateSIToFP(x, fp) : b_.CreateUIToFP(x, fp), *fy = is_signed ? b_.CreateSIToFP(y, fp) : b_.CreateUIToFP(y, fp);
  Value* q = b_.CreateFDiv(fx, fy);
  // INT_MIN / -1 is 2^31, outside the range of the conversion; lowering has excluded it for the threads that take part.
  q = b_.CreateFreeze(is_signed ? b_.CreateFPToSI(q, wide_t) : b_.CreateFPToUI(q, wide_t));
  return rem ? b_.CreateSub(x, b_.CreateMul(q, y)) : q;
}

// One division for a whole row. A row in which no thread takes part is computed along with the others, and its operands can be anything: 0, or INT_MIN / -1.
Value* Emitter::divide_scalar(Instruction& i, int row) {
  auto* c = cast<Instruction>(clone_scalar(i, row));
  Value *x = c->getOperand(0), *y = c->getOperand(1);
  if (const auto* k = dyn_cast<ConstantInt>(y); k && !k->isZero() && !k->isMinusOne()) return c;
  IRBuilderBase::InsertPointGuard guard(b_);
  b_.SetInsertPoint(c);
  const unsigned bits = i.getType()->getIntegerBitWidth();
  Value* traps = b_.CreateICmpEQ(y, b_.getIntN(bits, 0));
  if (i.getOpcode() == Instruction::SDiv || i.getOpcode() == Instruction::SRem) {
    traps = b_.CreateOr(traps, b_.CreateAnd(b_.CreateICmpEQ(y, b_.getInt(APInt::getAllOnes(bits))), b_.CreateICmpEQ(x, b_.getInt(APInt::getSignedMinValue(bits)))));
  }
  c->setOperand(1, b_.CreateSelect(traps, b_.getIntN(bits, 1), y));
  return c;
}

// ---- calls --------------------------------------------------------------------------------------------------------------------------------------------------

void Emitter::call(CallInst& c, const Mask& m) {
  if (const TileOpInfo op = tile_op(c); op.op != TileOp::None) return tile_operation(c, op, m);
  const ir::IntrInfo what = intrinsic(c);
  if (is_position(what.id)) return position(c);
  if (what.id == Intr::DynShared || what.id == Intr::GridId || what.id == Intr::SharedSize) {
    return set_scalar(c, [&](int) { return load_launch_constant(b_, what, out_->getArg(kLaunchArg)); });
  }
  if (what.id == Intr::Trap) return trap(m);
  if (what.id == Intr::Exit || is_barrier(c)) refuse("internal error: " + callee_name(c).str() + " left");
  if (what.convergent) return warp(c, what, m);
  if (isa<IntrinsicInst>(c)) return vector_intrinsic(c);
  if (!c.getCalledFunction()) refuse("indirect call");
  if (callee_name(c).starts_with("gw_rt_")) return runtime_call(c, m);
  math(c, m);
}

void Emitter::vector_intrinsic(CallInst& c) {
  const Intrinsic::ID id = c.getIntrinsicID();
  if (id == Intrinsic::assume || id == Intrinsic::donothing || id == Intrinsic::experimental_noalias_scope_decl || cast<IntrinsicInst>(c).isLifetimeStartOrEnd() ||
      isa<DbgInfoIntrinsic>(c)) return;
  if (!shapes_.of(&c).varying()) return set_scalar(c, [&](int r) { return clone_scalar(c, r); });
  if (isTriviallyVectorizable(id)) {
    SmallVector<Type*, 3> types;
    if (isVectorIntrinsicWithOverloadTypeAtArg(id, -1)) types.push_back(wide(c.getType()));
    for (unsigned a = 0; a < c.arg_size(); a++) {
      if (!isVectorIntrinsicWithOverloadTypeAtArg(id, a)) continue;
      Type* t = c.getArgOperand(a)->getType();
      types.push_back(isVectorIntrinsicWithScalarOpAtArg(id, a) ? t : wide(t));
    }
    return set_vec(c, [&](int r, int p) {
      SmallVector<Value*, 4> args;
      for (unsigned a = 0; a < c.arg_size(); a++) {
        Value* v = c.getArgOperand(a);
        args.push_back(isVectorIntrinsicWithScalarOpAtArg(id, a) ? scalar(v, r) : vec(v, r, p));
      }
      return b_.CreateIntrinsic(id, types, args);
    });
  }
  if (!c.doesNotAccessMemory()) refuse("intrinsic " + callee_name(c).str());
  set_vec(c, [&](int r, int p) {  // rare: one by one
    Value* v = PoisonValue::get(wide(c.getType()));
    for (int l = 0; l < lanes_; l++) {
      SmallVector<Value*, 4> args;
      for (Value* a : c.args()) args.push_back(isa<Constant>(a) ? a : b_.CreateExtractElement(vec(a, r, p), uint64_t(l)));
      v = b_.CreateInsertElement(v, b_.CreateCall(c.getCalledFunction(), args), uint64_t(l));
    }
    return v;
  });
}

// Functions of the math library, and gw.* arithmetic, which jit::expand_arithmetic_intrinsics() lowers for vectors too.
void Emitter::math(CallInst& c, const Mask& m) {
  if (!c.doesNotAccessMemory()) refuse("call of " + callee_name(c).str());
  if (!shapes_.of(&c).varying()) {
    if (auto* st = dyn_cast<StructType>(c.getType())) {
      Values calls;
      for (int r = 0; r < rows_of(&c); r++) calls.push_back(clone_scalar(c, r));
      for (unsigned k = 0; k < st->getNumElements(); k++) {
        for (Value* v : calls) field_[{&c, k}].scalar.push_back(b_.CreateExtractValue(v, k));
      }
      return;
    }
    return set_scalar(c, [&](int r) { return clone_scalar(c, r); });
  }
  const std::string name = callee_name(c).str();
  int n = lanes_;  // lanes per call: at most one register
  Function* wide_fn = nullptr;
  if (const auto* info = mathlib::lookup(name)) {
    n = std::min<int>(lanes_, info->ty == Ty::F64 ? 8 : 16);
    const bool approx = options_.contract & GW_CONTRACT_APPROX_MATH;
    wide_fn = mathlib::declare_vector(m_, name, n, approx);
    if (wide_fn && approx && info->approx_max_ulp != 0 && options_.used_contract) *options_.used_contract |= GW_CONTRACT_APPROX_MATH;
  }
  const bool library = wide_fn != nullptr;
  auto* st = dyn_cast<StructType>(c.getType());
  if (!library) {
    if (!intrinsic(c)) refuse("call of unknown function " + name);
    if (st) refuse("vector version of " + name);
    SmallVector<Type*, 3> args;
    for (Value* a : c.args()) args.push_back(wide(a->getType()));
    wide_fn = cast<Function>(m_.getOrInsertFunction(name + ".v" + std::to_string(n), FunctionType::get(wide(c.getType()), args, false)).getCallee());
    wide_fn->copyAttributesFrom(c.getCalledFunction());
  }
  const unsigned fields = st ? st->getNumElements() : 1;
  SmallVector<Values, 2> result(fields);
  for (int r = 0; r < rows_of(&c); r++) {
    for (int p = 0; p < parts_; p++) {
      SmallVector<Values, 2> pieces(fields);
      for (int at = 0; at < lanes_; at += n) {
        SmallVector<int, 16> pick;
        for (int l = 0; l < n; l++) pick.push_back(at + l);
        auto piece = [&](Value* v) { return n == lanes_ ? v : b_.CreateShuffleVector(v, pick); };
        SmallVector<Value*, 4> args;
        for (Value* a : c.args()) args.push_back(piece(vec(a, r, p)));
        if (library) args.push_back(piece(part_mask(m, r, p)));
        Value* v = b_.CreateCall(wide_fn, args);
        for (unsigned k = 0; k < fields; k++) pieces[k].push_back(st ? b_.CreateExtractValue(v, k) : v);
      }
      for (unsigned k = 0; k < fields; k++) result[k].push_back(pieces[k].size() == 1 ? pieces[k][0] : concatenateVectors(b_, pieces[k]));
    }
  }
  if (!st) { rep_[&c].vec = result[0]; return; }
  for (unsigned k = 0; k < fields; k++) field_[{&c, k}].vec = result[k];
}

// Once per thread, in order.
void Emitter::runtime_call(CallInst& c, const Mask& m) {
  const StringRef name = callee_name(c);
  if (!options_.may_call_runtime) refuse("runtime call in an inline entry");
  if (name == "gw_rt_clock64" || name == "gw_rt_globaltimer") return set_scalar(c, [&](int) { return b_.CreateCall(c.getCalledFunction()); });
  SmallVector<Value*, 4> arguments(c.arg_begin(), c.arg_end());
  SmallVector<Type*, 1> results;
  if (!c.getType()->isVoidTy()) results.push_back(c.getType());
  const std::vector<Rep> made = for_each_thread(m, arguments, results, [&](ArrayRef<Value*> a, MutableArrayRef<Value*> result) {
    Value* v = b_.CreateCall(c.getCalledFunction(), a);
    if (!result.empty()) result[0] = v;
  });
  if (!made.empty()) rep_[&c] = made[0];
}

void Emitter::trap(const Mask& m) {
  if (!options_.may_call_runtime) refuse("trap in an inline entry");
  auto fail = [&](int row, Value* lane) {
    Type *ptr = b_.getPtrTy(), *i32 = b_.getInt32Ty();
    auto fn = m_.getOrInsertFunction("gw_rt_trap", FunctionType::get(b_.getVoidTy(), {ptr, ptr, i32, b_.getInt64Ty()}, false));
    b_.CreateCall(fn, {out_->getArg(kLaunchArg), out_->getArg(kWorkerArg), b_.getInt32(GW_ERROR_LAUNCH_FAILURE), linear_thread(row, lane)});
  };
  // The first thread that arrives ends the launch.
  for (int r = 0; r < rows_; r++) {
    for (int p = 0; p < parts_; p++) {
      Value* who = bits(m, r, p);
      if_then(b_, b_.CreateICmpNE(who, b_.getIntN(lanes_, 0)), [&] {
        Value* lane = b_.CreateZExtOrTrunc(b_.CreateBinaryIntrinsic(Intrinsic::cttz, who, b_.getTrue()), b_.getInt32Ty());
        fail(r, b_.CreateAdd(lane, b_.getInt32(p * lanes_)));
      });
    }
  }
}

// ---- operations on the tile -----------------------------------------------------------------------------------------------------------------------------------

void Emitter::tile_operation(CallInst& c, TileOpInfo op, const Mask& m) {
  Type* i32 = b_.getInt32Ty();
  // Number of active threads for which `v` (null: anything) holds.
  auto count = [&](Value* v) -> Value* {
    if (t_.threads() == 1) return v ? b_.CreateZExt(scalar(v, 0), i32) : static_cast<Value*>(b_.getInt32(1));
    const Mask who = v ? both(m, v, false) : m;
    if (who.all) return b_.getInt32(t_.threads());
    Value* n = b_.getInt32(0);
    for (int r = 0; r < rows_; r++) {
      for (int p = 0; p < parts_; p++) n = b_.CreateAdd(n, b_.CreateZExtOrTrunc(b_.CreateUnaryIntrinsic(Intrinsic::ctpop, bits(who, r, p)), i32));
    }
    return n;
  };
  auto slot_address = [&](const ContextSlot& s, int index, uint64_t size) {
    return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), out_->getArg(kContextArg), s.offset + index * size);
  };
  switch (op.op) {
    case TileOp::Gid: case TileOp::Thread: case TileOp::Lane: return position(c);
    case TileOp::Private:
      return set_scalar(c, [&](int) { return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), out_->getArg(kContextArg), options_.private_offset); });
    case TileOp::Clip: case TileOp::Rows: case TileOp::Strip: return;
    case TileOp::State: return set_scalar(c, [&](int) { return out_->getArg(kStateArg); });
    case TileOp::All:
      return set_scalar(c, [&](int) -> Value* {
        Value* v = c.getArgOperand(0);
        return t_.threads() == 1 ? scalar(v, 0) : b_.CreateNot(any(both(m, v, true)));
      });
    case TileOp::Count: return set_scalar(c, [&](int) { return count(c.getArgOperand(0)); });
    case TileOp::Park: {
      // Threads of one tile that wait at different places can never continue: result -1.
      Value *old = b_.CreateLoad(i32, result_), *k = b_.getInt32(op.index);
      Value* fits = b_.CreateOr(b_.CreateICmpEQ(old, b_.getInt32(0)), b_.CreateICmpEQ(old, k));
      b_.CreateStore(b_.CreateSelect(fits, k, b_.getInt32(-1)), result_);
      return;
    }
    case TileOp::Contribute: {
      Value* header = out_->getArg(kAuxArg);
      auto add = [&](uint64_t offset, Value* n) {
        Value* p = b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), header, offset);
        b_.CreateStore(b_.CreateAdd(b_.CreateLoad(i32, p), n), p);
      };
      add(offsetof(BlockHeader, yes), count(c.getArgOperand(0)));
      add(offsetof(BlockHeader, arrived), count(nullptr));
      return;
    }
    case TileOp::Total:
      return set_scalar(c, [&](int) {
        const uint64_t offset = op.index ? offsetof(BlockHeader, last_arrived) : offsetof(BlockHeader, last_yes);
        return b_.CreateLoad(i32, b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), out_->getArg(kAuxArg), offset));
      });
    case TileOp::Save: {
      const ContextSlot& s = suspend_.slots[op.index];
      Value* v = c.getArgOperand(0);
      Type* t = v->getType()->isIntegerTy(1) ? b_.getInt8Ty() : v->getType();
      const uint64_t size = dl_.getTypeAllocSize(t);
      if (s.scope != ContextSlot::PerThread || t_.threads() == 1) {
        for (int r = 0; r < (s.scope == ContextSlot::PerRow ? rows_ : 1); r++) {
          // The threads agreed on the value before the kernel was split at its barriers. Simplification afterwards may have merged blocks so that the analysis no
          // longer sees it (the entry of a loop that became a join): any thread that is here will do.
          Value* x = !shapes_.of(v).varying() ? scalar(v, r) : s.scope == ContextSlot::PerRow ? last_active(m, v, r, r + 1) : last_active(m, v, 0, rows_);
          b_.CreateAlignedStore(x->getType() == t ? x : b_.CreateZExt(x, t), slot_address(s, r, size), Align(size));
        }
        return;
      }
      for (int r = 0; r < rows_; r++) {
        for (int p = 0; p < parts_; p++) {
          Value *x = vec(v, r, p), *to = slot_address(s, (r * parts_ + p) * lanes_, size);
          if (v->getType() != t) x = b_.CreateZExt(x, wide(t));
          if (m.all) b_.CreateAlignedStore(x, to, Align(size));
          else b_.CreateMaskedStore(x, to, Align(size), part_mask(m, r, p));  // others may have saved theirs already
        }
      }
      return;
    }
    case TileOp::Restore: {
      const ContextSlot& s = suspend_.slots[op.index];
      Type* t = c.getType()->isIntegerTy(1) ? b_.getInt8Ty() : c.getType();
      const uint64_t size = dl_.getTypeAllocSize(t);
      auto narrow = [&](Value* v) { return c.getType() == t ? v : b_.CreateICmpNE(v, Constant::getNullValue(v->getType())); };
      if (!shapes_.of(&c).varying()) return set_scalar(c, [&](int r) { return narrow(b_.CreateAlignedLoad(t, slot_address(s, r, size), Align(size))); });
      return set_vec(c, [&](int r, int p) { return narrow(b_.CreateAlignedLoad(wide(t), slot_address(s, (r * parts_ + p) * lanes_, size), Align(size))); });
    }
    case TileOp::Give: case TileOp::Peer: case TileOp::Members: case TileOp::Yes: case TileOp::Same: return exchange(c, op);
    case TileOp::Yield: refuse("internal error: yield left");
    case TileOp::None: break;
  }
}

// Warp operations of a tile of one thread: operands and results are in the header of the block.
void Emitter::exchange(CallInst& c, TileOpInfo op) {
  Type *i32 = b_.getInt32Ty(), *i64 = b_.getInt64Ty();
  auto at = [&](uint64_t offset) { return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), out_->getArg(kAuxArg), offset); };
  auto one = [&](Value* v) { rep_[&c].scalar = {v}; };
  switch (op.op) {
    case TileOp::Give: {
      Value* lane = b_.CreateAnd(b_.CreateTrunc(own_thread(), i32), 31);
      b_.CreateStore(scalar(c.getArgOperand(0), 0), b_.CreateGEP(i64, at(offsetof(BlockHeader, next_given)), b_.CreateZExt(lane, i64)));
      Value *yes = b_.CreateLoad(i32, at(offsetof(BlockHeader, next_yes_bits))), *bit = b_.CreateShl(b_.getInt32(1), lane);
      yes = b_.CreateSelect(scalar(c.getArgOperand(1), 0), b_.CreateOr(yes, bit), b_.CreateAnd(yes, b_.CreateNot(bit)));
      b_.CreateStore(yes, at(offsetof(BlockHeader, next_yes_bits)));
      return;
    }
    case TileOp::Peer: {
      Value* lane = b_.CreateZExt(b_.CreateAnd(scalar(c.getArgOperand(0), 0), 31), i64);
      return one(b_.CreateLoad(i64, b_.CreateGEP(i64, at(offsetof(BlockHeader, given)), lane)));
    }
    case TileOp::Members: return one(b_.CreateLoad(i32, at(offsetof(BlockHeader, members))));
    case TileOp::Yes: return one(b_.CreateLoad(i32, at(offsetof(BlockHeader, yes_bits))));
    case TileOp::Same: {
      Value* all = b_.CreateAlignedLoad(FixedVectorType::get(i64, 32), at(offsetof(BlockHeader, given)), Align(8));
      Value* same = b_.CreateBitCast(b_.CreateICmpEQ(all, b_.CreateVectorSplat(32, scalar(c.getArgOperand(0), 0))), i32);
      return one(b_.CreateAnd(same, b_.CreateLoad(i32, at(offsetof(BlockHeader, members)))));
    }
    default: refuse("internal error: not an exchange");
  }
}

}  // namespace gw::vec
