#include "vec/combine.h"

#include <llvm/Analysis/CFG.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>

using namespace llvm;

namespace gw::vec {

using Op = AtomicRMWInst;

Value* apply_atomic(Builder& b, Op::BinOp op, Value* old, Value* v) {
  auto pick = [&](Value* cond) { return b.CreateSelect(cond, old, v); };
  switch (op) {
    case Op::Xchg: return v;
    case Op::Add: return b.CreateAdd(old, v);
    case Op::Sub: return b.CreateSub(old, v);
    case Op::And: return b.CreateAnd(old, v);
    case Op::Nand: return b.CreateNot(b.CreateAnd(old, v));
    case Op::Or: return b.CreateOr(old, v);
    case Op::Xor: return b.CreateXor(old, v);
    case Op::Max: return pick(b.CreateICmpSGT(old, v));
    case Op::Min: return pick(b.CreateICmpSLE(old, v));
    case Op::UMax: return pick(b.CreateICmpUGT(old, v));
    case Op::UMin: return pick(b.CreateICmpULE(old, v));
    case Op::FAdd: return b.CreateFAdd(old, v);
    case Op::FSub: return b.CreateFSub(old, v);
    case Op::FMax: return b.CreateMaxNum(old, v);
    case Op::FMin: return b.CreateMinNum(old, v);
    case Op::UIncWrap: {
      Value* next = b.CreateAdd(old, ConstantInt::get(old->getType(), 1));
      return b.CreateSelect(b.CreateICmpUGE(old, v), Constant::getNullValue(old->getType()), next);
    }
    case Op::UDecWrap: {
      Value* next = b.CreateSub(old, ConstantInt::get(old->getType(), 1));
      Value* restart = b.CreateOr(b.CreateICmpEQ(old, Constant::getNullValue(old->getType())), b.CreateICmpUGT(old, v));
      return b.CreateSelect(restart, v, next);
    }
    default: refuse("atomic operation");
  }
}

Constant* neutral_operand(Op::BinOp op, Type* t) {
  const unsigned bits = t->getScalarSizeInBits();
  switch (op) {
    case Op::Add: case Op::Sub: case Op::Or: case Op::Xor: case Op::UMax: return Constant::getNullValue(t);
    case Op::And: case Op::UMin: return Constant::getAllOnesValue(t);
    case Op::Max: return ConstantInt::get(t, APInt::getSignedMinValue(bits));
    case Op::Min: return ConstantInt::get(t, APInt::getSignedMaxValue(bits));
    case Op::FAdd: return ConstantFP::getNegativeZero(t);
    default: return nullptr;
  }
}

static bool device_scope(const AtomicRMWInst& a) { return a.getSyncScopeID() != a.getContext().getOrInsertSyncScopeID("gw.cta"); }

// `i` is known not to touch the memory of `atomic`: see apply_guards() in prepare.cpp.
static bool separate(const Instruction& i, const Instruction& atomic) {
  const MDNode *theirs = atomic.getMetadata(LLVMContext::MD_alias_scope), *not_mine = i.getMetadata(LLVMContext::MD_noalias);
  if (!theirs || !not_mine) return false;
  return all_of(theirs->operands(), [&](const MDOperand& s) { return is_contained(not_mine->operands(), s); });
}

std::optional<CombineOp> combinable(const Function& f, bool reassociate) {
  std::optional<CombineOp> common;
  SmallVector<const AtomicRMWInst*, 4> atomics;
  for (const Instruction& i : instructions(f)) {
    const auto* a = dyn_cast<AtomicRMWInst>(&i);
    if (!a || !device_scope(*a)) continue;
    const Op::BinOp op = a->getOperation() == Op::Sub ? Op::Add : a->getOperation();
    if (!a->use_empty() || !neutral_operand(op, a->getType()) || (op == Op::FAdd && !reassociate)) return std::nullopt;
    if (common && (common->op != op || common->type != a->getType())) return std::nullopt;
    common = CombineOp{op, a->getType()};
    atomics.push_back(a);
  }
  if (!common) return std::nullopt;
  for (const Instruction& i : instructions(f)) {
    if (!i.mayReadOrWriteMemory() || is_contained(atomics, &i)) continue;
    if (isa<DbgInfoIntrinsic>(i) || (isa<LoadInst>(i) && i.hasMetadata(LLVMContext::MD_invariant_load))) continue;
    if (isa<FenceInst>(i) || isa<CallInst>(i)) return std::nullopt;
    for (const AtomicRMWInst* a : atomics) if (!separate(i, *a) && isPotentiallyReachable(a, &i)) return std::nullopt;
  }
  return common;
}

bool goes_through_cache(const Instruction& i, const std::optional<CombineOp>& c) {
  const auto* a = dyn_cast<AtomicRMWInst>(&i);
  return c && a && device_scope(*a);
}

// Writes an entry back and leaves it empty.
static Function* write_back(Module& m, const CombineOp& c) {
  constexpr const char* kName = "gw.vec.write_back";
  if (Function* f = m.getFunction(kName)) return f;
  LLVMContext& ctx = m.getContext();
  Builder b(ctx);
  auto* f = Function::Create(FunctionType::get(b.getVoidTy(), {b.getPtrTy()}, false), Function::InternalLinkage, kName, m);
  f->addFnAttr(Attribute::NoInline);
  f->addFnAttr(Attribute::NoUnwind);
  b.SetInsertPoint(BasicBlock::Create(ctx, "entry", f));
  Value *entry = f->getArg(0), *operand = b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), entry, 8);
  Value* address = b.CreateLoad(b.getInt64Ty(), entry);
  if_then(b, b.CreateICmpNE(address, b.getInt64(0)), [&] {
    Value* v = b.CreateLoad(c.type, operand);
    b.CreateAtomicRMW(c.op, b.CreateIntToPtr(address, b.getPtrTy()), v, Align(m.getDataLayout().getTypeStoreSize(c.type)), AtomicOrdering::Monotonic, SyncScope::System);
  });
  b.CreateStore(b.getInt64(0), entry);
  b.CreateStore(neutral_operand(c.op, c.type), operand);
  b.CreateRetVoid();
  return f;
}

Value* load_combine_mask(Builder& b, Value* cache) { return load_invariant(b, b.getInt64Ty(), cache, 0, "cache.mask"); }

void combine_atomic(Builder& b, const CombineOp& c, Value* cache, Value* mask, Value* address, Value* v) {
  Module& m = *b.GetInsertBlock()->getModule();
  const uint64_t size = m.getDataLayout().getTypeStoreSize(c.type);
  Type *i8 = b.getInt8Ty(), *i64 = b.getInt64Ty();
  Value* index = b.CreateAnd(b.CreateLShr(address, Log2_64(size)), mask);
  Value* entry = b.CreateGEP(i8, b.CreateConstInBoundsGEP1_64(i8, cache, kCombineHeader), b.CreateShl(index, 4));
  Value* hit = b.CreateICmpEQ(b.CreateLoad(i64, entry), address);
  Function* f = b.GetInsertBlock()->getParent();
  auto *miss = BasicBlock::Create(b.getContext(), "miss", f), *add = BasicBlock::Create(b.getContext(), "hit", f);
  b.CreateCondBr(hit, add, miss, MDNode::get(b.getContext(), {MDString::get(b.getContext(), "branch_weights"), ConstantAsMetadata::get(b.getInt32(64)),
                                                             ConstantAsMetadata::get(b.getInt32(1))}));
  b.SetInsertPoint(miss);
  b.CreateCall(write_back(m, c), {entry});
  b.CreateStore(address, entry);
  b.CreateBr(add);
  b.SetInsertPoint(add);
  Value* operand = b.CreateConstInBoundsGEP1_64(i8, entry, 8);
  b.CreateStore(apply_atomic(b, c.op, b.CreateLoad(c.type, operand), v), operand);
}

void open_combine_cache(Builder& b, Value* cache, Value* updates) {
  // Entries: a power of two, at most a quarter of the updates, so that emptying and flushing cost little.
  Value* n = b.CreateBinaryIntrinsic(Intrinsic::umin, b.CreateBinaryIntrinsic(Intrinsic::umax, b.CreateLShr(updates, 2), b.getInt64(64)), b.getInt64(kCombineEntries));
  Value* bits = b.CreateSub(b.getInt64(63), b.CreateBinaryIntrinsic(Intrinsic::ctlz, n, b.getTrue()));
  Value* entries = b.CreateShl(b.getInt64(1), bits);
  b.CreateStore(b.CreateSub(entries, b.getInt64(1)), cache);
  // Address 0 marks an empty entry; its operand is never read before write_back() has made it neutral.
  b.CreateMemSet(b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), cache, kCombineHeader), b.getInt8(0), b.CreateShl(entries, 4), Align(64));
}

void flush_combine_cache(Builder& b, const CombineOp& c, Value* cache) {
  Module& m = *b.GetInsertBlock()->getModule();
  Value* end = b.CreateShl(b.CreateAdd(load_combine_mask(b, cache), b.getInt64(1)), 4);
  for_range(b, b.getInt64(0), end, b.getInt64(16), "flush", [&](Value* at) {
    Value* entry = b.CreateGEP(b.getInt8Ty(), b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), cache, kCombineHeader), at);
    if_then(b, b.CreateICmpNE(b.CreateLoad(b.getInt64Ty(), entry), b.getInt64(0)), [&] { b.CreateCall(write_back(m, c), {entry}); });
  });
}

}  // namespace gw::vec
