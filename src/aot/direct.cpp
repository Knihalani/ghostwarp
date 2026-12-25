#include "aot/direct.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/IntrinsicsX86.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include <array>

#include "base/kernel_ir.h"
#include "ghostwarp/fastpath.h"
#include "jit/canonical.h"
#include "mathlib/mathlib.h"

namespace gw::aot {
namespace {

using namespace llvm;
using Vec3 = std::array<Value*, 3>;
struct Position { Vec3 tid, ctaid, ntid, nctaid; };

class Emitter {
 public:
  Emitter(jit::BackendInput& in, const jit::CompileSpec& spec)
      : in_(in), spec_(spec), m_(*in.module), c_(*in.ctx), i32_(Type::getInt32Ty(c_)), i64_(Type::getInt64Ty(c_)), ptr_(PointerType::get(c_, 0)) {}

  gwResult run(jit::Emitted* out) {
    if (!make_body()) return set_error(unsupported("direct: " + why_));
    range_ = make_range();
    out->blocks = make_blocks()->getName();
    if (in_.info->gid_only) out->box = make_box()->getName();
    if ((spec_.entries & jit::kInline) && inline_allowed()) out->inlined = make_inline()->getName();
    out->traits.notes = "direct loops, any grid and block";
    return GW_OK;
  }

 private:
  // The kernel with its position as arguments: body(params, tid, ctaid, ntid, nctaid).
  bool make_body() {
    Function& k = *in_.kernel;
    SmallVector<Type*, 16> types{ptr_};
    types.append(12, i32_);
    body_ = Function::Create(FunctionType::get(Type::getVoidTy(c_), types, false), GlobalValue::InternalLinkage, in_.symbol_prefix + "body", m_);
    ValueToValueMapTy map;
    map[k.getArg(0)] = body_->getArg(0);
    map[k.getArg(1)] = PoisonValue::get(ptr_);  // no shared memory in a free iteration space
    SmallVector<ReturnInst*, 4> returns;
    CloneFunctionInto(body_, &k, map, CloneFunctionChangeType::LocalChangesOnly, returns);
    body_->setDSOLocal(true);        // cloning copied this from the kernel, which has external linkage
    body_->setAttributes({});
    body_->addFnAttr(Attribute::AlwaysInline);
    body_->addFnAttr(Attribute::NoUnwind);
    k.deleteBody();
    group_ = MDNode::getDistinct(c_, {});
    SmallVector<Instruction*, 16> dead;
    for (Instruction& i : instructions_of(*body_)) {
      if (i.mayReadOrWriteMemory()) i.setMetadata(LLVMContext::MD_access_group, group_);
      auto* call = dyn_cast<CallInst>(&i);
      const Function* f = call ? call->getCalledFunction() : nullptr;
      if (!f) continue;
      const ir::IntrInfo what = ir::parse(f->getName());
      const int base = what.id == ir::Intr::Tid ? 1 : what.id == ir::Intr::Ctaid ? 4 : what.id == ir::Intr::Ntid ? 7 : what.id == ir::Intr::Nctaid ? 10 : 0;
      if (base) {
        call->replaceAllUsesWith(body_->getArg(unsigned(base + what.axis)));
        dead.push_back(call);
      } else if (what.id == ir::Intr::DynShared) {
        call->replaceAllUsesWith(ConstantInt::get(i32_, 0));
        dead.push_back(call);
      } else if (what && what.id >= ir::Intr::LaneId && what.id <= ir::Intr::Redux) {
        why_ = "uses " + f->getName().str();
        return false;
      }
    }
    for (Instruction* i : dead) i->eraseFromParent();
    return true;
  }
  static SmallVector<std::reference_wrapper<Instruction>, 64> instructions_of(Function& f) {
    SmallVector<std::reference_wrapper<Instruction>, 64> v;
    for (BasicBlock& b : f) for (Instruction& i : b) v.push_back(i);
    return v;
  }

  // for (i = lo; i != hi; ++i) body(i), entered only if lo < hi.
  template <class F> void loop(IRBuilder<>& b, Value* lo, Value* hi, bool threads, F body) {
    Function* f = b.GetInsertBlock()->getParent();
    BasicBlock *before = b.GetInsertBlock(), *head = BasicBlock::Create(c_, "loop", f), *done = BasicBlock::Create(c_, "done", f);
    b.CreateCondBr(b.CreateICmpULT(lo, hi), head, done);
    b.SetInsertPoint(head);
    PHINode* i = b.CreatePHI(lo->getType(), 2);
    i->addIncoming(lo, before);
    body(static_cast<Value*>(i));
    Value* next = b.CreateNUWAdd(i, ConstantInt::get(lo->getType(), 1));
    i->addIncoming(next, b.GetInsertBlock());
    auto* back = b.CreateCondBr(b.CreateICmpNE(next, hi), head, done);
    if (threads) {
      auto flag = [&](const char* name, Constant* v) { return MDNode::get(c_, {MDString::get(c_, name), ConstantAsMetadata::get(v)}); };
      auto* md = MDNode::getDistinct(c_, {nullptr, MDNode::get(c_, {MDString::get(c_, "llvm.loop.parallel_accesses"), group_}), flag("llvm.loop.vectorize.enable", b.getTrue())});
      md->replaceOperandWith(0, md);
      back->setMetadata(LLVMContext::MD_loop, md);
    }
    b.SetInsertPoint(done);
  }

  Function* function(const char* name, Type* result, ArrayRef<Type*> args, bool external) {
    auto* f = Function::Create(FunctionType::get(result, args, false), external ? GlobalValue::ExternalLinkage : GlobalValue::InternalLinkage, in_.symbol_prefix + name, m_);
    f->addFnAttr(Attribute::NoUnwind);
    if (!external) f->addFnAttr(Attribute::AlwaysInline);
    f->addFnAttr("prefer-vector-width", spec_.isa >= Isa::Avx512Base ? "512" : "256");
    if (spec_.isa >= Isa::Avx512Base) f->addFnAttr("min-legal-vector-width", "512");
    BasicBlock::Create(c_, "entry", f);
    return f;
  }
  Value* field(IRBuilder<>& b, Value* base, uint64_t offset, Type* t, uint64_t align) {
    LoadInst* l = b.CreateAlignedLoad(t, b.CreateConstGEP1_64(b.getInt8Ty(), base, offset), Align(align));
    l->setMetadata(LLVMContext::MD_invariant_load, MDNode::get(c_, {}));
    return l;
  }
  Vec3 dims(IRBuilder<>& b, Value* base, uint64_t offset) {
    return {field(b, base, offset, i32_, 4), field(b, base, offset + 4, i32_, 4), field(b, base, offset + 8, i32_, 4)};
  }

  // range(params, ntid, nctaid, ctaid, lo, hi): threads [lo, hi) of tid in block ctaid. gid_only kernels are called with ctaid 0 and global ids instead.
  Function* make_range() {
    SmallVector<Type*, 16> types{ptr_};
    types.append(15, i32_);
    Function* f = function("range", Type::getVoidTy(c_), types, false);
    IRBuilder<> b(&f->getEntryBlock());
    auto arg3 = [&](unsigned at) { return Vec3{f->getArg(at), f->getArg(at + 1), f->getArg(at + 2)}; };
    const Vec3 ntid = arg3(1), nctaid = arg3(4), ctaid = arg3(7), lo = arg3(10), hi = arg3(13);
    loop(b, lo[2], hi[2], false, [&](Value* z) {
      loop(b, lo[1], hi[1], false, [&](Value* y) {
        loop(b, lo[0], hi[0], true, [&](Value* x) {
          b.CreateCall(body_, {f->getArg(0), x, y, z, ctaid[0], ctaid[1], ctaid[2], ntid[0], ntid[1], ntid[2], nctaid[0], nctaid[1], nctaid[2]});
        });
      });
    });
    b.CreateRetVoid();
    return f;
  }
  void call_range(IRBuilder<>& b, Value* params, Vec3 ntid, Vec3 nctaid, Vec3 ctaid, Vec3 lo, Vec3 hi) {
    SmallVector<Value*, 16> a{params};
    for (const Vec3* v : {&ntid, &nctaid, &ctaid, &lo, &hi}) a.append(v->begin(), v->end());
    b.CreateCall(range_, a);
  }
  Vec3 zeros() { Value* z = ConstantInt::get(i32_, 0); return {z, z, z}; }
  static Vec3 times(IRBuilder<>& b, Vec3 x, Vec3 y) { return {b.CreateMul(x[0], y[0]), b.CreateMul(x[1], y[1]), b.CreateMul(x[2], y[2])}; }

  Function* make_blocks() {
    Function* f = function("blocks", Type::getVoidTy(c_), {ptr_, ptr_, i64_, i64_}, true);
    IRBuilder<> b(&f->getEntryBlock());
    Value* launch = f->getArg(0);
    Value* params = field(b, launch, offsetof(GwLaunch, params), ptr_, 8);
    const Vec3 grid = dims(b, launch, offsetof(GwLaunch, grid)), block = dims(b, launch, offsetof(GwLaunch, block));
    if (in_.info->gid_only) {  // a row of blocks is one box when the grid is a line
      auto *line = BasicBlock::Create(c_, "line", f), *general = BasicBlock::Create(c_, "general", f);
      Value* one = ConstantInt::get(i32_, 1);
      b.CreateCondBr(b.CreateAnd(b.CreateICmpEQ(grid[1], one), b.CreateICmpEQ(grid[2], one)), line, general);
      b.SetInsertPoint(line);
      call_range(b, params, block, grid, zeros(), {b.CreateMul(b.CreateTrunc(f->getArg(2), i32_), block[0]), zeros()[1], zeros()[2]},
                 {b.CreateMul(b.CreateTrunc(f->getArg(3), i32_), block[0]), block[1], block[2]});
      b.CreateRetVoid();
      b.SetInsertPoint(general);
    }
    loop(b, f->getArg(2), f->getArg(3), false, [&](Value* index) {
      Value *gx = b.CreateZExt(grid[0], i64_), *gy = b.CreateZExt(grid[1], i64_), *row = b.CreateUDiv(index, gx);
      const Vec3 ctaid{b.CreateTrunc(b.CreateURem(index, gx), i32_), b.CreateTrunc(b.CreateURem(row, gy), i32_), b.CreateTrunc(b.CreateUDiv(row, gy), i32_)};
      if (in_.info->gid_only) {
        const Vec3 lo = times(b, ctaid, block);
        call_range(b, params, block, grid, zeros(), lo, {b.CreateAdd(lo[0], block[0]), b.CreateAdd(lo[1], block[1]), b.CreateAdd(lo[2], block[2])});
      } else {
        call_range(b, params, block, grid, ctaid, zeros(), block);
      }
    });
    b.CreateRetVoid();
    return f;
  }

  Function* make_box() {
    Function* f = function("box", Type::getVoidTy(c_), {ptr_, ptr_, ptr_}, true);
    IRBuilder<> b(&f->getEntryBlock());
    Value *launch = f->getArg(0), *box = f->getArg(2);
    call_range(b, field(b, launch, offsetof(GwLaunch, params), ptr_, 8), dims(b, launch, offsetof(GwLaunch, block)), dims(b, launch, offsetof(GwLaunch, grid)), zeros(),
               dims(b, box, 0), dims(b, box, 12));
    b.CreateRetVoid();
    return f;
  }

  bool inline_allowed() const {
    return in_.info->gid_only && in_.info->free_iteration_space() && !in_.info->host_visible_effects && !in_.info->uses_recursion && spec_.inline_budget;
  }

  // int inlined(void* const* args, const gwFastPlan* plan): see fastpath.h.
  Function* make_inline() {
    Function* f = function("inline", i32_, {ptr_, ptr_}, true);
    IRBuilder<> b(&f->getEntryBlock());
    Value *args = f->getArg(0), *plan = f->getArg(1);
    AllocaInst* params = b.CreateAlloca(ArrayType::get(b.getInt8Ty(), std::max(1u, in_.info->param_bytes) + 63), nullptr, "params");
    params->setAlignment(Align(64));
    AllocaInst *saved = b.CreateAlloca(i32_), *wanted = b.CreateAlloca(i32_);
    const Vec3 grid = dims(b, plan, offsetof(gwFastPlan, grid_xy)), block = dims(b, plan, offsetof(gwFastPlan, block_xy));
    Vec3 g{grid[0], grid[1], field(b, plan, offsetof(gwFastPlan, grid_z), i32_, 4)}, n{block[0], block[1], field(b, plan, offsetof(gwFastPlan, block_z), i32_, 4)};
    Value* threads = ConstantInt::get(i64_, 1);
    for (int a = 0; a < 3; a++) threads = b.CreateMul(threads, b.CreateMul(b.CreateZExt(g[size_t(a)], i64_), b.CreateZExt(n[size_t(a)], i64_)));
    auto *decline = BasicBlock::Create(c_, "decline", f), *accept = BasicBlock::Create(c_, "accept", f);
    const uint64_t most = std::max<uint64_t>(1, spec_.inline_budget / std::max(1u, in_.summary->instructions));
    b.CreateCondBr(b.CreateICmpUGT(threads, ConstantInt::get(i64_, most)), decline, accept);
    IRBuilder<>(decline).CreateRet(ConstantInt::get(i32_, 0));
    b.SetInsertPoint(accept);
    for (const auto& [i, p] : llvm::enumerate(in_.info->params)) {
      b.CreateMemCpy(b.CreateConstGEP1_64(b.getInt8Ty(), params, p.offset), Align(p.align), field(b, args, 8 * i, ptr_, 8), Align(p.align), p.size);
    }
    const uint32_t mode = in_.info->mxcsr(spec_.contract);
    const bool fp = in_.summary->fp_ops != 0 || in_.summary->math_calls != 0;
    if (fp) {
      b.CreateIntrinsic(b.getVoidTy(), Intrinsic::x86_sse_stmxcsr, {saved});
      auto *change = BasicBlock::Create(c_, "change_mode", f), *run = BasicBlock::Create(c_, "run", f);
      b.CreateCondBr(b.CreateICmpEQ(b.CreateAnd(b.CreateLoad(i32_, saved), 0xFFC0), b.getInt32(mode & 0xFFC0)), run, change);
      IRBuilder<> s(change);
      s.CreateStore(b.getInt32(mode), wanted);
      s.CreateIntrinsic(b.getVoidTy(), Intrinsic::x86_sse_ldmxcsr, {wanted});
      s.CreateBr(run);
      b.SetInsertPoint(run);
    }
    call_range(b, params, n, g, zeros(), zeros(), times(b, g, n));
    if (fp) b.CreateIntrinsic(b.getVoidTy(), Intrinsic::x86_sse_ldmxcsr, {saved});
    b.CreateRet(ConstantInt::get(i32_, 1));
    return f;
  }

  jit::BackendInput& in_;
  const jit::CompileSpec& spec_;
  Module& m_;
  LLVMContext& c_;
  Type *i32_, *i64_, *ptr_;
  Function *body_ = nullptr, *range_ = nullptr;
  MDNode* group_ = nullptr;
  std::string why_;
};

class DirectBackend : public jit::Backend {
 public:
  jit::BackendId id() const override { return jit::BackendId::Scalar; }
  std::vector<jit::Proposal> propose(const KernelInfo& k, const analysis::KernelSummary&, const GwLaunch&, std::span<const Range>, uint32_t entries,
                                     uint32_t contract) const override {
    if (!k.free_iteration_space()) return {};
    jit::Proposal p;
    p.spec.backend = id();
    p.spec.isa = isa();
    p.spec.entries = entries;
    p.spec.contract = contract;
    p.spec.inline_budget = 4096;
    p.cost = 10;
    p.compile_us = 20000;
    return {p};
  }
  Expected<jit::Emitted> emit(jit::BackendInput in, const jit::CompileSpec& spec) const override {
    if (!in.info->free_iteration_space()) return unsupported("direct: threads of the kernel depend on each other");
    jit::expand_arithmetic_intrinsics(*in.module);
    jit::Emitted out;
    if (Emitter(in, spec).run(&out) != GW_OK) return Error{GW_ERROR_NOT_SUPPORTED, std::string(error_detail())};
    if (const gwResult r = mathlib::link(*in.module, spec.isa); r != GW_OK && r != GW_ERROR_NOT_IMPLEMENTED) return Error{r, std::string(error_detail())};
    out.module = std::move(in.module);
    return out;
  }
};

}  // namespace

std::unique_ptr<jit::Backend> make_direct_backend() { return std::make_unique<DirectBackend>(); }

}  // namespace gw::aot
