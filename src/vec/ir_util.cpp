#include "vec/ir_util.h"

#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Target/TargetMachine.h>

#include <cstdlib>

using namespace llvm;

namespace gw::vec {

void if_then(Builder& b, Value* cond, function_ref<void()> then) {
  Function* f = b.GetInsertBlock()->getParent();
  auto* yes = BasicBlock::Create(b.getContext(), "then", f);
  auto* done = BasicBlock::Create(b.getContext(), "endif", f);
  b.CreateCondBr(cond, yes, done);
  b.SetInsertPoint(yes);
  then();
  b.CreateBr(done);
  b.SetInsertPoint(done);
}

void if_else(Builder& b, Value* cond, function_ref<void()> then, function_ref<void()> otherwise) {
  Function* f = b.GetInsertBlock()->getParent();
  auto* yes = BasicBlock::Create(b.getContext(), "then", f);
  auto* no = BasicBlock::Create(b.getContext(), "else", f);
  auto* done = BasicBlock::Create(b.getContext(), "endif", f);
  b.CreateCondBr(cond, yes, no);
  b.SetInsertPoint(yes);
  then();
  b.CreateBr(done);
  b.SetInsertPoint(no);
  otherwise();
  b.CreateBr(done);
  b.SetInsertPoint(done);
}

void for_range(Builder& b, Value* lo, Value* hi, Value* step, const char* name, function_ref<void(Value*)> body) {
  Function* f = b.GetInsertBlock()->getParent();
  auto* loop = BasicBlock::Create(b.getContext(), name, f);
  auto* done = BasicBlock::Create(b.getContext(), Twine(name) + ".end", f);
  BasicBlock* before = b.GetInsertBlock();
  b.CreateCondBr(b.CreateICmpSLT(lo, hi), loop, done);
  b.SetInsertPoint(loop);
  PHINode* i = b.CreatePHI(lo->getType(), 2, name);
  i->addIncoming(lo, before);
  body(i);
  Value* next = b.CreateAdd(i, step, Twine(name) + ".next", false, true);
  i->addIncoming(next, b.GetInsertBlock());
  b.CreateCondBr(b.CreateICmpSLT(next, hi), loop, done);
  b.SetInsertPoint(done);
}

void do_while(Builder& b, const char* name, function_ref<Value*()> body) {
  Function* f = b.GetInsertBlock()->getParent();
  auto* loop = BasicBlock::Create(b.getContext(), name, f);
  auto* done = BasicBlock::Create(b.getContext(), Twine(name) + ".end", f);
  b.CreateBr(loop);
  b.SetInsertPoint(loop);
  Value* again = body();
  b.CreateCondBr(again, loop, done);
  b.SetInsertPoint(done);
}

AllocaInst* entry_alloca(Builder& b, Type* type, const Twine& name, uint64_t align) {
  BasicBlock& entry = b.GetInsertBlock()->getParent()->getEntryBlock();
  Builder e(&entry, entry.begin());
  AllocaInst* a = e.CreateAlloca(type, nullptr, name);
  if (align) a->setAlignment(Align(align));
  return a;
}

LoadInst* load_invariant(Builder& b, Type* type, Value* base, uint64_t offset, const Twine& name) {
  Value* p = offset ? b.CreateConstInBoundsGEP1_64(b.getInt8Ty(), base, offset) : base;
  LoadInst* l = b.CreateLoad(type, p, name);
  l->setMetadata(LLVMContext::MD_invariant_load, MDNode::get(b.getContext(), {}));
  return l;
}

Value* fp_min_max(Builder& b, Value* x, Value* y, bool max) {
  Type* t = x->getType();
  Type* bits = t->isVectorTy() ? VectorType::getInteger(cast<VectorType>(t)) : static_cast<Type*>(b.getIntNTy(t->getScalarSizeInBits()));
  // Equal values: +0 and -0 differ in the sign bit only. Or gives -0 for min, and gives +0 for max.
  Value *ix = b.CreateBitCast(x, bits), *iy = b.CreateBitCast(y, bits);
  Value* zero = b.CreateBitCast(max ? b.CreateAnd(ix, iy) : b.CreateOr(ix, iy), t);
  Value* first = max ? b.CreateFCmpOGT(x, y) : b.CreateFCmpOLT(x, y);
  Value* v = b.CreateSelect(b.CreateFCmpOEQ(x, y), zero, b.CreateSelect(first, x, y));
  v = b.CreateSelect(b.CreateFCmpUNO(y, y), x, v);
  return b.CreateSelect(b.CreateFCmpUNO(x, x), y, v);
}

bool dump_requested(const char* what) {
  static const char* wanted = std::getenv("GW_VEC_DUMP");
  return wanted && StringRef(wanted) == what;
}

StringRef callee_name(const Instruction& i) {
  const auto* c = dyn_cast<CallInst>(&i);
  const Function* f = c ? c->getCalledFunction() : nullptr;
  return f ? f->getName() : StringRef();
}

ir::IntrInfo intrinsic(const Instruction& i) {
  StringRef n = callee_name(i);
  return n.starts_with("gw.") ? ir::parse(std::string_view(n.data(), n.size())) : ir::IntrInfo{};
}

bool calls_runtime(const Function& f) {
  return any_of(instructions(f), [](const Instruction& i) { return callee_name(i).starts_with("gw_rt_") || intrinsic(i).id == ir::Intr::Trap; });
}
bool is_barrier(const Instruction& i) {
  const ir::Intr id = intrinsic(i).id;
  return id == ir::Intr::Barrier || id == ir::Intr::BarrierPopc || id == ir::Intr::BarrierAnd || id == ir::Intr::BarrierOr;
}

bool is_warp_op(const Instruction& i) {
  const ir::Intr id = intrinsic(i).id;
  return id == ir::Intr::ActiveMask || (id >= ir::Intr::WarpSync && id <= ir::Intr::Redux);
}

bool is_position(ir::Intr id) {
  switch (id) {
    case ir::Intr::Tid: case ir::Intr::Ntid: case ir::Intr::Ctaid: case ir::Intr::Nctaid:
    case ir::Intr::LaneId: case ir::Intr::WarpId: case ir::Intr::NWarpId: return true;
    default: return false;
  }
}

struct PassRunner::Impl {
  LoopAnalysisManager loops;
  FunctionAnalysisManager functions;
  CGSCCAnalysisManager sccs;
  ModuleAnalysisManager modules;
};

PassRunner::PassRunner(TargetMachine* tm) : p_(std::make_unique<Impl>()) {
  PassBuilder pb(tm);
  pb.registerModuleAnalyses(p_->modules);
  pb.registerCGSCCAnalyses(p_->sccs);
  pb.registerFunctionAnalyses(p_->functions);
  pb.registerLoopAnalyses(p_->loops);
  pb.crossRegisterProxies(p_->loops, p_->functions, p_->sccs, p_->modules);
}
PassRunner::~PassRunner() = default;

void PassRunner::run(Function& f, function_ref<void(FunctionPassManager&)> add_passes) {
  FunctionPassManager passes;
  add_passes(passes);
  passes.run(f, p_->functions);
  p_->functions.clear(f, f.getName());  // callers edit the function between runs
}

}  // namespace gw::vec
