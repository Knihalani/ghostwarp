#include "random_kernel.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>

#include <csetjmp>

#include "support/mini_jit.h"

namespace gwt {
using namespace llvm;
using gw::ParamKind;
using gw::analysis::Mode;

gw::KernelInfo random_kernel_info() {
  gw::KernelInfo k;
  k.name = "kernel";
  const auto add = [&](uint32_t offset, uint8_t size, ParamKind kind) {
    k.params.push_back({offset, size, size, kind});
    k.slots.push_back({gw::Slot::Param, kind, size, uint16_t(k.slots.size()), offset});
  };
  add(offsetof(RandomParams, a), 8, ParamKind::Pointer);
  add(offsetof(RandomParams, b), 8, ParamKind::Pointer);
  add(offsetof(RandomParams, c), 8, ParamKind::Pointer);
  add(offsetof(RandomParams, n), 4, ParamKind::Int);
  add(offsetof(RandomParams, m), 4, ParamKind::Int);
  add(offsetof(RandomParams, w), 8, ParamKind::Int);
  add(offsetof(RandomParams, u), 4, ParamKind::UInt);
  k.param_bytes = offsetof(RandomParams, tail);
  return k;
}

namespace {

class Generator {
 public:
  Generator(uint64_t seed, Module& m) : rng_(seed), m_(m), ctx_(m.getContext()), b_(ctx_) {}

  void run() {
    Type* ptr = b_.getPtrTy();
    f_ = Function::Create(FunctionType::get(b_.getVoidTy(), {ptr, ptr}, false), Function::ExternalLinkage, "kernel", m_);
    f_->addParamAttr(0, Attribute::NoAlias);
    f_->addParamAttr(0, Attribute::ReadOnly);
    f_->addParamAttr(1, Attribute::NoAlias);
    b_.SetInsertPoint(BasicBlock::Create(ctx_, "entry", f_));
    const gw::KernelInfo info = random_kernel_info();
    for (const gw::Slot& s : info.slots) {
      auto* load = b_.CreateAlignedLoad(b_.getIntNTy(8 * s.size), b_.CreateConstGEP1_64(b_.getInt8Ty(), f_->getArg(0), s.offset), Align(s.size));
      load->setMetadata(LLVMContext::MD_invariant_load, MDNode::get(ctx_, {}));
      slots_.push_back(load);
    }
    for (const char* axis : {"x", "y"}) {
      Value* t = position("gw.tid.", axis);
      Value* w = position("gw.ntid.", axis);
      Value* c = position("gw.ctaid.", axis);
      Value* g = b_.CreateAdd(b_.CreateMul(c, w), t);
      ints_.insert(ints_.end(), {g, g, g, g, t, c, w});
      if (axis[0] == 'x') ints_.push_back(position("gw.nctaid.", axis));
    }
    ints_.insert(ints_.end(), {slots_[3], slots_[3], slots_[4], slots_[6]});
    block(0);
    b_.CreateRetVoid();
  }

 private:
  int pick(int n) { return int(rng_() % uint64_t(n)); }
  bool chance(int percent) { return pick(100) < percent; }
  Value* position(const std::string& what, const char* axis) {
    Function* f = cast<Function>(m_.getOrInsertFunction(what + axis, b_.getInt32Ty()).getCallee());
    f->setDoesNotAccessMemory();
    f->setDoesNotThrow();
    f->addFnAttr(Attribute::WillReturn);
    return b_.CreateCall(f);
  }

  Value* integer(int depth) {  // i32
    if (depth <= 0 || chance(30)) return chance(25) ? b_.getInt32(uint32_t(pick(12) - 4)) : ints_[size_t(pick(int(ints_.size())))];
    Value* x = integer(depth - 1);
    const uint32_t d = uint32_t(1 + pick(9));
    switch (pick(20)) {
      case 0:
      case 1:
      case 2:
      case 3:
      case 4: return b_.CreateAdd(x, integer(depth - 1));
      case 5:
      case 6: return b_.CreateSub(x, integer(depth - 1));
      case 7:
      case 8: return b_.CreateMul(x, chance(60) ? static_cast<Value*>(b_.getInt32(d)) : integer(0));
      case 9: return b_.CreateUDiv(x, b_.getInt32(d));
      case 10: return b_.CreateSDiv(x, b_.getInt32(d));
      case 11: return b_.CreateURem(x, chance(70) ? static_cast<Value*>(b_.getInt32(d)) : b_.CreateOr(slots_[3], b_.getInt32(1)));
      case 12: return b_.CreateSRem(x, b_.getInt32(d));
      case 13: return b_.CreateAnd(x, b_.getInt32((1u << pick(5)) - (chance(80) ? 1 : 3)));
      case 14: return chance(50) ? b_.CreateShl(x, pick(4)) : b_.CreateAShr(x, pick(4));
      case 15: return b_.CreateBinaryIntrinsic(chance(50) ? Intrinsic::smax : Intrinsic::umax, x, integer(depth - 1));
      case 16: return b_.CreateBinaryIntrinsic(chance(50) ? Intrinsic::smin : Intrinsic::umin, x, integer(depth - 1));
      case 17: return b_.CreateSelect(condition(1), x, integer(depth - 1));
      case 18: return b_.CreateLShr(x, pick(3));
      default: return b_.CreateAnd(b_.CreateLoad(b_.getInt32Ty(), pointer(depth - 1)), b_.getInt32(chance(50) ? 15 : -1));
    }
  }
  Value* wide(int depth) {  // i64
    if (chance(10)) return slots_[5];
    Value* x = integer(depth);
    Value* y = chance(65) ? b_.CreateSExt(x, b_.getInt64Ty()) : b_.CreateZExt(x, b_.getInt64Ty());
    if (chance(15)) y = b_.CreateAdd(y, chance(50) ? static_cast<Value*>(b_.getInt64(uint64_t(pick(9) - 4))) : wide(0));
    return y;
  }
  Value* condition(int depth) {
    static constexpr CmpInst::Predicate kPredicates[] = {CmpInst::ICMP_SLT, CmpInst::ICMP_SLT, CmpInst::ICMP_ULT, CmpInst::ICMP_SGE, CmpInst::ICMP_SLE,
                                                         CmpInst::ICMP_EQ,  CmpInst::ICMP_NE,  CmpInst::ICMP_UGT, CmpInst::ICMP_ULE, CmpInst::ICMP_SGT};
    if (depth > 0 && chance(25)) {
      Value *x = condition(depth - 1), *y = condition(depth - 1);
      return chance(50) ? b_.CreateLogicalAnd(x, y) : chance(50) ? b_.CreateOr(x, y) : b_.CreateLogicalOr(x, y);
    }
    if (chance(5)) return b_.CreateNot(condition(0));
    const CmpInst::Predicate p = kPredicates[pick(10)];
    if (chance(15)) return b_.CreateICmp(p, wide(1), wide(1));
    return b_.CreateICmp(p, integer(1), chance(60) ? integer(0) : integer(1));
  }
  Value* base() { return b_.CreateIntToPtr(slots_[size_t(pick(3))], b_.getPtrTy()); }
  Value* pointer(int depth) {
    Value* root = !pointers_.empty() && chance(25) ? pointers_[size_t(pick(int(pointers_.size())))] : base();
    if (chance(6)) root = b_.CreateSelect(condition(0), root, base());
    Value* offset = b_.CreateMul(wide(depth), b_.getInt64(chance(70) ? 4 : chance(50) ? 8 : 1));
    if (chance(20)) offset = b_.CreateAdd(offset, b_.getInt64(uint64_t(4 * (pick(7) - 3))));
    return b_.CreateGEP(b_.getInt8Ty(), root, offset);
  }

  void access() {
    Value* p = pointer(2);
    const int kind = pick(10);
    Type* t = chance(75) ? b_.getInt32Ty() : chance(50) ? b_.getInt64Ty() : b_.getInt8Ty();
    if (kind < 5) {
      Value* v = b_.CreateAlignedLoad(t, p, Align(1));
      if (chance(10) && t == b_.getInt32Ty()) ints_.push_back(v);
      else { Value* q = pointer(1); b_.CreateAlignedStore(v, q, Align(1)); }  // keep the load alive
    } else if (kind < 9) b_.CreateAlignedStore(ConstantInt::get(t, 1), p, Align(1));
    else {
      static constexpr AtomicRMWInst::BinOp kOps[] = {AtomicRMWInst::Add, AtomicRMWInst::Add, AtomicRMWInst::Max, AtomicRMWInst::Xchg};
      if (t == b_.getInt8Ty()) t = b_.getInt32Ty();
      auto* a = b_.CreateAtomicRMW(kOps[pick(4)], p, ConstantInt::get(t, 3), Align(4), AtomicOrdering::Monotonic, ctx_.getOrInsertSyncScopeID("gw.device"));
      if (chance(20)) b_.CreateAlignedStore(a, pointer(1), Align(1));
    }
  }

  // Statements, with values defined in nested blocks forgotten at their end.
  void block(int depth) {
    for (int n = 1 + pick(3); n > 0 && budget_ > 0; n--, budget_--) {
      const size_t ints = ints_.size(), pointers = pointers_.size();
      const int kind = pick(10);
      if (kind < 5 || depth >= 3) { access(); continue; }
      if (kind < 7) branch(depth);
      else loop(depth);
      ints_.resize(ints);
      pointers_.resize(pointers);
    }
  }
  BasicBlock* fresh(const char* name) { return BasicBlock::Create(ctx_, name, f_); }
  void branch(int depth) {
    BasicBlock *yes = fresh("then"), *no = fresh("else"), *end = fresh("endif");
    const bool two = chance(40);
    b_.CreateCondBr(condition(1), yes, two ? no : end);
    const size_t ints = ints_.size();
    b_.SetInsertPoint(yes);
    block(depth + 1);
    Value* v = integer(1);
    BasicBlock* from_yes = b_.GetInsertBlock();
    b_.CreateBr(end);
    ints_.resize(ints);
    if (!two) { no->eraseFromParent(); b_.SetInsertPoint(end); return; }
    b_.SetInsertPoint(no);
    block(depth + 1);
    Value* w = integer(1);
    BasicBlock* from_no = b_.GetInsertBlock();
    b_.CreateBr(end);
    ints_.resize(ints);
    b_.SetInsertPoint(end);
    PHINode* phi = b_.CreatePHI(b_.getInt32Ty(), 2);
    phi->addIncoming(v, from_yes);
    phi->addIncoming(w, from_no);
    if (chance(50)) { Value* q = b_.CreateGEP(b_.getInt8Ty(), base(), b_.CreateMul(b_.CreateSExt(phi, b_.getInt64Ty()), b_.getInt64(4))); b_.CreateAlignedStore(b_.getInt32(7), q, Align(1)); }
  }
  void loop(int depth) {
    // for (i = first; i < bound; i += step), tested at the top or at the bottom, sometimes with a break, sometimes with pointers that move or trade places
    BasicBlock *head = fresh("head"), *body = fresh("body"), *latch = fresh("latch"), *end = fresh("exit");
    const bool top = chance(55), down = chance(20), breaks = chance(20), swaps = chance(20), advances = chance(25);
    const uint32_t step = uint32_t(chance(70) ? 1 : 1 + pick(3));
    Value *first = chance(60) ? static_cast<Value*>(b_.getInt32(uint32_t(pick(3)))) : integer(1), *bound = integer(chance(70) ? 0 : 1);
    if (down) std::swap(first, bound);
    static constexpr CmpInst::Predicate kUp[] = {CmpInst::ICMP_SLT, CmpInst::ICMP_SLT, CmpInst::ICMP_SLE, CmpInst::ICMP_ULT, CmpInst::ICMP_NE};
    static constexpr CmpInst::Predicate kDown[] = {CmpInst::ICMP_SGT, CmpInst::ICMP_SGE, CmpInst::ICMP_SGT, CmpInst::ICMP_UGT, CmpInst::ICMP_NE};
    const CmpInst::Predicate p = (down ? kDown : kUp)[pick(5)];
    Value *q0 = base(), *q1 = base();
    BasicBlock* before = b_.GetInsertBlock();
    if (!top && chance(60)) b_.CreateCondBr(b_.CreateICmp(p, first, bound), head, end);  // the guard of a rotated loop
    else b_.CreateBr(head);
    b_.SetInsertPoint(head);
    PHINode* i = b_.CreatePHI(b_.getInt32Ty(), 2);
    PHINode *r0 = nullptr, *r1 = nullptr;
    if (swaps || advances) { r0 = b_.CreatePHI(b_.getPtrTy(), 2); r1 = b_.CreatePHI(b_.getPtrTy(), 2); }
    i->addIncoming(first, before);
    if (top) b_.CreateCondBr(b_.CreateICmp(p, i, bound), body, end);
    else b_.CreateBr(body);
    b_.SetInsertPoint(body);
    ints_.insert(ints_.end(), {i, i, i});
    if (r0) pointers_.insert(pointers_.end(), {r0, r1});
    block(depth + 1);
    if (breaks) b_.CreateCondBr(condition(1), latch, end);
    else b_.CreateBr(latch);
    b_.SetInsertPoint(latch);
    Value* next = b_.CreateAdd(i, b_.getInt32(down ? 0 - step : step));
    if (r0) {
      Value* moved = advances ? b_.CreateGEP(b_.getInt8Ty(), r0, chance(70) ? b_.getInt64(uint64_t(4 * (pick(5) - 2))) : b_.CreateSExt(ints_[size_t(pick(int(ints_.size())))], b_.getInt64Ty()))
                              : static_cast<Value*>(r0);
      r0->addIncoming(q0, before);
      r1->addIncoming(q1, before);
      r0->addIncoming(swaps ? r1 : moved, latch);
      r1->addIncoming(swaps ? moved : r1, latch);
    }
    i->addIncoming(next, latch);
    if (top) b_.CreateBr(head);
    else b_.CreateCondBr(b_.CreateICmp(p, next, bound), head, end);
    b_.SetInsertPoint(end);
  }

  std::mt19937_64 rng_;
  Module& m_;
  LLVMContext& ctx_;
  IRBuilder<> b_;
  Function* f_ = nullptr;
  std::vector<Value*> slots_, ints_, pointers_;
  int budget_ = 9;
};

void optimise(Module& m, const char* pipeline) {
  LoopAnalysisManager lam;
  FunctionAnalysisManager fam;
  CGSCCAnalysisManager cam;
  ModuleAnalysisManager mam;
  PassBuilder pb;
  pb.registerModuleAnalyses(mam);
  pb.registerCGSCCAnalyses(cam);
  pb.registerFunctionAnalyses(fam);
  pb.registerLoopAnalyses(lam);
  pb.crossRegisterProxies(lam, fam, cam, mam);
  ModulePassManager pm;
  if (Error e = pb.parsePassPipeline(pm, pipeline)) report_fatal_error(std::move(e));
  pm.run(m, mam);
}

}  // namespace

std::unique_ptr<Module> random_kernel(uint64_t seed, LLVMContext& ctx) {
  auto m = std::make_unique<Module>("random", ctx);
  const auto machine = host_machine();
  m->setTargetTriple(machine->getTargetTriple().str());
  m->setDataLayout(machine->createDataLayout());
  Generator(seed, *m).run();
  static constexpr const char* kPipelines[] = {"function(simplifycfg)", "function(instcombine<no-verify-fixpoint>,simplifycfg)", "function(instcombine<no-verify-fixpoint>,simplifycfg,loop-simplify,loop(loop-rotate),instcombine<no-verify-fixpoint>,early-cse,simplifycfg)",
                                               "function(instcombine<no-verify-fixpoint>,gvn,simplifycfg,loop-simplify,lcssa,loop(loop-rotate,indvars),instcombine<no-verify-fixpoint>,simplifycfg)"};
  optimise(*m, kPipelines[seed % 4]);
  if (verifyModule(*m, &errs())) report_fatal_error("random kernel: invalid module");
  return m;
}

std::string print(const Module& m) {
  std::string s;
  raw_string_ostream(s) << m;
  return s;
}

// ---- watching -------------------------------------------------------------------------------------------------------------------------------

namespace {
// State of the launch being watched; tests are single-threaded.
uint32_t position[12];               // tid, ctaid, ntid, nctaid
std::vector<Observed>* events;
int fuel;
std::jmp_buf out_of_fuel;

template <int I> uint32_t read_position() { return position[I]; }
void burn(int n) {
  if ((fuel -= n) < 0) std::longjmp(out_of_fuel, 1);
}
uint64_t observe(uint64_t address, uint32_t size, uint32_t mode, uint32_t op) {
  burn(5);
  events->push_back({address, size, Mode(mode), (op & 256) != 0, uint8_t(op), {position[0], position[1], position[2], position[3], position[4], position[5]}});
  return gw::mix64(address * 31 + 7);
}
void tick() { burn(1); }
}  // namespace

struct Watcher::Impl { MiniJit jit; void (*kernel)(const void*, void*) = nullptr; };

Watcher::Watcher(const Module& source) : p_(new Impl) {
  auto ctx = std::make_unique<LLVMContext>();
  auto m = parse_ir(print(source), *ctx);
  Function& f = *m->getFunction("kernel");
  IRBuilder<> b(*ctx);
  FunctionCallee observe_fn = m->getOrInsertFunction("observe", b.getInt64Ty(), b.getInt64Ty(), b.getInt32Ty(), b.getInt32Ty(), b.getInt32Ty());
  FunctionCallee tick_fn = m->getOrInsertFunction("tick", b.getVoidTy());
  std::vector<Instruction*> accesses;
  for (Instruction& i : instructions(f))
    if ((isa<LoadInst>(i) && !i.hasMetadata(LLVMContext::MD_invariant_load)) || isa<StoreInst>(i) || isa<AtomicRMWInst>(i)) accesses.push_back(&i);
  for (Instruction* i : accesses) {
    b.SetInsertPoint(i);
    Type* t = isa<AtomicRMWInst>(i) ? i->getType() : getLoadStoreType(i);
    uint32_t mode = isa<LoadInst>(i) ? 1 : 2, op = 0;
    Value* pointer = getLoadStorePointerOperand(i);
    if (auto* a = dyn_cast<AtomicRMWInst>(i)) {
      mode = 4;
      op = unsigned(a->getOperation()) + 1;
      if (a->use_empty() && a->getOperation() != AtomicRMWInst::Xchg) op |= 256;
      pointer = a->getPointerOperand();
      if (t->isIntegerTy(64)) op |= 64;
    }
    Value* r = b.CreateCall(observe_fn, {b.CreatePtrToInt(pointer, b.getInt64Ty()), b.getInt32(t->getIntegerBitWidth() / 8), b.getInt32(mode), b.getInt32(op)});
    if (!i->getType()->isVoidTy()) i->replaceAllUsesWith(b.CreateTrunc(r, t));
    i->eraseFromParent();
  }
  for (BasicBlock& block : f) {
    b.SetInsertPoint(&block, block.getFirstInsertionPt());
    b.CreateCall(tick_fn);
  }
  p_->jit.define("observe", reinterpret_cast<const void*>(&observe));
  p_->jit.define("tick", reinterpret_cast<const void*>(&tick));
  p_->jit.define("gw.tid.x", reinterpret_cast<const void*>(&read_position<0>));
  p_->jit.define("gw.tid.y", reinterpret_cast<const void*>(&read_position<1>));
  p_->jit.define("gw.ctaid.x", reinterpret_cast<const void*>(&read_position<3>));
  p_->jit.define("gw.ctaid.y", reinterpret_cast<const void*>(&read_position<4>));
  p_->jit.define("gw.ntid.x", reinterpret_cast<const void*>(&read_position<6>));
  p_->jit.define("gw.ntid.y", reinterpret_cast<const void*>(&read_position<7>));
  p_->jit.define("gw.nctaid.x", reinterpret_cast<const void*>(&read_position<9>));
  p_->jit.add(std::move(m), std::move(ctx), false);
  p_->kernel = p_->jit.fn<void (*)(const void*, void*)>("kernel");
}
Watcher::~Watcher() = default;

bool Watcher::run(const gw::GwLaunch& launch, std::vector<Observed>* out) {
  out->clear();
  events = out;
  fuel = 200000;
  for (int a = 0; a < 3; a++) { position[6 + a] = launch.block[a]; position[9 + a] = launch.grid[a]; }
  if (setjmp(out_of_fuel)) return false;
  uint32_t* const p = position;
  for (p[5] = 0; p[5] < launch.grid[2]; p[5]++)
    for (p[4] = 0; p[4] < launch.grid[1]; p[4]++)
      for (p[3] = 0; p[3] < launch.grid[0]; p[3]++)
        for (p[2] = 0; p[2] < launch.block[2]; p[2]++)
          for (p[1] = 0; p[1] < launch.block[1]; p[1]++)
            for (p[0] = 0; p[0] < launch.block[0]; p[0]++) p_->kernel(launch.params, nullptr);
  return true;
}

}  // namespace gwt
