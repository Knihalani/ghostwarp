#include "vec/prepare.h"

#include <llvm/Analysis/AssumptionCache.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/OptimizationRemarkEmitter.h>
#include <llvm/Analysis/ScalarEvolution.h>
#include <llvm/Analysis/ScalarEvolutionExpressions.h>
#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/Analysis/TargetTransformInfo.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/CFG.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InlineAsm.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/MDBuilder.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/CorrelatedValuePropagation.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/IndVarSimplify.h>
#include <llvm/Transforms/Scalar/LICM.h>
#include <llvm/Transforms/Scalar/LoopPassManager.h>
#include <llvm/Transforms/Scalar/SCCP.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/Scalarizer.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <llvm/Transforms/Utils/FixIrreducible.h>
#include <llvm/Transforms/Utils/LCSSA.h>
#include <llvm/Transforms/Utils/Local.h>
#include <llvm/Transforms/Utils/LoopSimplify.h>
#include <llvm/Transforms/Utils/LowerMemIntrinsics.h>
#include <llvm/Transforms/Utils/LowerSwitch.h>
#include <llvm/Transforms/Utils/UnifyFunctionExitNodes.h>
#include <llvm/Transforms/Utils/UnrollLoop.h>

#include <map>

#include "vec/guards.h"
#include "vec/linear_index.h"
#include "vec/shape.h"

using namespace llvm;
using namespace llvm::PatternMatch;

namespace gw::vec {
namespace {

using ir::Intr;

template <class Match> SmallVector<Instruction*, 16> collect(Function& f, Match match) {
  SmallVector<Instruction*, 16> found;
  for (Instruction& i : instructions(f)) if (match(i)) found.push_back(&i);
  return found;
}

// `contract` on a mul and an add means "may be fused". Decide it here, by a rule that depends on nothing but the canonical IR, so that all tiles and the scalar
// back end compute the same bits. An fmul with several uses is not fused.
void fuse_contractible(Function& f) {
  auto fusible = [](Value* v) {
    auto* m = dyn_cast<Instruction>(v);
    return m && m->getOpcode() == Instruction::FMul && m->hasAllowContract() && m->hasOneUse() ? m : nullptr;
  };
  auto candidates = collect(f, [](Instruction& i) {
    return (i.getOpcode() == Instruction::FAdd || i.getOpcode() == Instruction::FSub) && i.hasAllowContract();
  });
  for (Instruction* i : candidates) {
    Builder b(i);
    const bool sub = i->getOpcode() == Instruction::FSub;
    Value *x = i->getOperand(0), *y = i->getOperand(1), *fused = nullptr;
    auto fma = [&](Value* p, Value* q, Value* r) { return b.CreateIntrinsic(Intrinsic::fma, {i->getType()}, {p, q, r}); };
    if (Instruction* m = fusible(x)) {
      fused = fma(m->getOperand(0), m->getOperand(1), sub ? b.CreateFNeg(y) : y);
    } else if (Instruction* m = fusible(y)) {
      fused = fma(sub ? b.CreateFNeg(m->getOperand(0)) : m->getOperand(0), m->getOperand(1), x);
    }
    if (!fused) continue;
    i->replaceAllUsesWith(fused);
    i->eraseFromParent();
  }
  for (Instruction& i : instructions(f)) {
    if (isa<FPMathOperator>(i)) i.setFastMathFlags(FastMathFlags());
    if (auto* c = dyn_cast<IntrinsicInst>(&i); c && c->getIntrinsicID() == Intrinsic::fmuladd) {
      c->setCalledFunction(Intrinsic::getDeclaration(f.getParent(), Intrinsic::fma, {c->getType()}));
    }
  }
}

// gw.exit ends the thread: a return. Nothing comes back from a trap, so what follows it may as well be a return.
void lower_thread_ends(Function& f) {
  for (Instruction* i : collect(f, [](Instruction& i) { return intrinsic(i).id == Intr::Exit; })) {
    changeToUnreachable(i);  // everything behind it is dead
  }
  for (BasicBlock& bb : f) {
    if (auto* u = dyn_cast<UnreachableInst>(bb.getTerminator())) {
      ReturnInst::Create(f.getContext(), nullptr, u);
      u->eraseFromParent();
    }
  }
}

// Values of type {T, i1} come from cmpxchg, warp operations and math functions with two results. Take them apart where they are made.
void take_aggregates_apart(Function& f) {
  for (Instruction* i : collect(f, [](Instruction& i) { return i.getType()->isStructTy() && !isa<InsertValueInst>(i); })) {
    if (isa<PHINode>(i) || isa<SelectInst>(i) || isa<LoadInst>(i)) refuse("aggregate value in a register");
    SmallVector<ExtractValueInst*, 4> uses;
    for (User* u : i->users()) {
      auto* e = dyn_cast<ExtractValueInst>(u);
      if (!e) refuse("aggregate value in a register");
      uses.push_back(e);
    }
    DenseMap<unsigned, Value*> field;
    Builder b(i->getNextNode());
    for (ExtractValueInst* e : uses) {
      if (e->getNumIndices() != 1) refuse("nested aggregate value");
      Value*& v = field[e->getIndices()[0]];
      if (!v) v = b.CreateExtractValue(i, e->getIndices()[0]);
      e->replaceAllUsesWith(v);
      e->eraseFromParent();
    }
  }
}

// Copies and fills become loops of ordinary loads and stores.
void lower_memory_intrinsics(Function& f) {
  const TargetTransformInfo tti(f.getParent()->getDataLayout());
  for (Instruction* i : collect(f, [](Instruction& i) { return isa<MemIntrinsic>(i); })) {
    if (auto* c = dyn_cast<MemCpyInst>(i)) expandMemCpyAsLoop(c, tti);
    else if (auto* s = dyn_cast<MemSetInst>(i)) expandMemSetAsLoop(s);
    else if (!expandMemMoveAsLoop(cast<MemMoveInst>(i), tti)) refuse("memmove");
    i->eraseFromParent();
  }
}

// Which memory an address (i64) belongs to. Resolved while the allocas of the thread are still there: each thread has its own.
void resolve_address_spaces(Function& f) {
  auto wanted = [](Instruction& i) {
    const Intr id = intrinsic(i).id;
    return id == Intr::IsShared || id == Intr::IsLocal || id == Intr::IsGlobal;
  };
  const DataLayout& dl = f.getParent()->getDataLayout();
  for (Instruction* i : collect(f, wanted)) {
    Builder b(i);
    Value* p = i->getOperand(0);
    auto inside = [&](Value* base, Value* bytes) { return b.CreateICmpULT(b.CreateSub(p, b.CreatePtrToInt(base, p->getType())), bytes); };
    auto shared = [&]() -> Value* {
      FunctionCallee bytes = f.getParent()->getOrInsertFunction("gw.sharedsize", FunctionType::get(b.getInt64Ty(), false));
      cast<Function>(bytes.getCallee())->setDoesNotAccessMemory();
      cast<Function>(bytes.getCallee())->setDoesNotThrow();
      cast<Function>(bytes.getCallee())->setWillReturn();
      return inside(f.getArg(1), b.CreateCall(bytes));
    };
    auto local = [&]() -> Value* {
      Value* any = b.getFalse();
      for (Instruction& a : f.getEntryBlock()) {
        if (auto* own = dyn_cast<AllocaInst>(&a)) any = b.CreateOr(any, inside(own, b.getInt64(own->getAllocationSize(dl).value().getFixedValue())));
      }
      return any;
    };
    const Intr id = intrinsic(*i).id;
    Value* v = id == Intr::IsShared ? shared() : id == Intr::IsLocal ? local() : b.CreateNot(b.CreateOr(shared(), local()));
    i->replaceAllUsesWith(v);
    i->eraseFromParent();
  }
}

bool has_vector_values(const Function& f) {
  for (const Instruction& i : instructions(f)) {
    if (i.getType()->isVectorTy()) return true;
    for (const Value* o : i.operands()) if (o->getType()->isVectorTy()) return true;
  }
  return false;
}

// ---- slots -----------------------------------------------------------------------------------------------------------------------------------------------

// The slot that an instruction loads, or -1.
int slot_of(const Instruction& i, const Function& f, const KernelInfo& info) {
  const auto* l = dyn_cast<LoadInst>(&i);
  if (!l) return -1;
  APInt offset(64, 0);
  const DataLayout& dl = f.getParent()->getDataLayout();
  const Value* base = l->getPointerOperand()->stripAndAccumulateConstantOffsets(dl, offset, true);
  const uint64_t size = dl.getTypeStoreSize(l->getType());
  for (size_t k = 0; k < info.slots.size(); k++) {
    const Slot& s = info.slots[k];
    if (s.size != size || s.offset != offset.getZExtValue()) continue;
    if (s.source == Slot::Param ? base == f.getArg(0) : isa<GlobalVariable>(base) && base->getName() == info.globals[s.index]) return int(k);
  }
  return -1;
}

// What the back end may assume about the launch: constants, ranges, separate buffers.
void apply_guards(Function& f, const KernelInfo& info, const jit::CompileSpec& spec, std::vector<jit::Guard>* used) {
  if (spec.guards.empty()) return;
  LLVMContext& ctx = f.getContext();
  std::vector<SmallVector<LoadInst*, 2>> loads(info.slots.size());
  DenseMap<const Value*, int> slot_value;
  for (Instruction& i : instructions(f)) {
    if (const int k = slot_of(i, f, info); k >= 0) loads[k].push_back(cast<LoadInst>(&i)), slot_value[&i] = k;
  }
  auto use = [&](const jit::Guard& g) { if (!is_contained(*used, g)) used->push_back(g); };

  // Which pairs of slots are known to be separate: marked on the accesses before constants make the slots disappear.
  std::map<int, SmallVector<int, 4>> apart;
  for (const jit::Guard& g : spec.guards) {
    if (g.kind != jit::Guard::NoAlias || g.a >= loads.size() || g.b >= loads.size()) continue;
    apart[g.a].push_back(g.b);
    apart[g.b].push_back(g.a);
  }
  if (!apart.empty()) {
    MDBuilder md(ctx);
    MDNode* domain = md.createAnonymousAliasScopeDomain("gw.slots");
    std::map<int, MDNode*> scope;
    for (auto& [k, others] : apart) scope[k] = md.createAnonymousAliasScope(domain, "slot");
    bool any = false;
    for (Instruction& i : instructions(f)) {
      const Value* p = nullptr;
      if (auto* l = dyn_cast<LoadInst>(&i)) p = l->getPointerOperand();
      if (auto* s = dyn_cast<StoreInst>(&i)) p = s->getPointerOperand();
      if (auto* a = dyn_cast<AtomicRMWInst>(&i)) p = a->getPointerOperand();
      if (auto* a = dyn_cast<AtomicCmpXchgInst>(&i)) p = a->getPointerOperand();
      if (!p) continue;
      const auto* root = dyn_cast<IntToPtrInst>(getUnderlyingObject(p, 0));
      auto it = root ? slot_value.find(root->getOperand(0)) : slot_value.end();
      if (it == slot_value.end() || !apart.count(it->second)) continue;
      SmallVector<Metadata*, 4> others;
      for (int o : apart[it->second]) others.push_back(scope[o]);
      i.setMetadata(LLVMContext::MD_alias_scope, MDNode::get(ctx, {scope[it->second]}));
      i.setMetadata(LLVMContext::MD_noalias, MDNode::get(ctx, others));
      any = true;
    }
    if (any) for (const jit::Guard& g : spec.guards) if (g.kind == jit::Guard::NoAlias) use(g);
  }

  for (const jit::Guard& g : spec.guards) {
    if (g.a >= loads.size()) continue;
    for (LoadInst* l : loads[g.a]) {
      if (l->use_empty()) continue;
      Type* t = l->getType();
      const unsigned bits = t->getPrimitiveSizeInBits();
      if (g.kind == jit::Guard::SlotEquals && (t->isIntegerTy() || t->isFloatingPointTy())) {
        Constant* c = ConstantInt::get(Type::getIntNTy(ctx, bits), g.value);
        l->replaceAllUsesWith(ConstantExpr::getBitCast(c, t));
        use(g);
      } else if (g.kind == jit::Guard::SlotInRange && t->isIntegerTy() && int64_t(g.value) <= int64_t(g.value2)) {
        const APInt lo(bits, g.value, true), hi = APInt(bits, g.value2, true) + 1;
        if (lo != hi) l->setMetadata(LLVMContext::MD_range, MDBuilder(ctx).createRange(lo, hi)), use(g);
      }
    }
  }
}

// ---- position ---------------------------------------------------------------------------------------------------------------------------------------------

class Positions {
 public:
  Positions(Function& f, const jit::CompileSpec& spec, std::vector<jit::Guard>* used) : f_(f), spec_(spec), b_(f.getContext()) {
    for (const jit::Guard& g : spec.guards) {
      if (g.kind == jit::Guard::GridAtMost && g.a < 3 && g.value) at_most_[g.a] = g.value, used->push_back(g);
    }
  }

  ~Positions() { if (anchor_) anchor_->eraseFromParent(); }
  Positions(const Positions&) = delete;
  Positions& operator=(const Positions&) = delete;

  // One call of each function, at the top of the kernel.
  void hoist() {
    BasicBlock& entry = f_.getEntryBlock();
    b_.SetInsertPoint(&entry, entry.getFirstNonPHIOrDbgOrAlloca());
    anchor_ = b_.Insert(new FreezeInst(PoisonValue::get(b_.getInt1Ty())));
    b_.SetInsertPoint(anchor_);
    for (Instruction* i : collect(f_, [](Instruction& i) { return is_position(intrinsic(i).id); })) {
      const ir::IntrInfo what = intrinsic(*i);
      Value*& v = value_[{what.id, what.axis}];
      if (!v) v = b_.CreateCall(cast<CallInst>(i)->getCalledFunction());
      i->replaceAllUsesWith(v);
      i->eraseFromParent();
    }
    lane_and_warp();
  }

  // ctaid * ntid + tid becomes the global id, in 32 and 64 bits, also in the middle of a longer sum.
  void fold_global_ids() {
    for (int a = 0; a < 3; a++) {
      Value *tid = get(Intr::Tid, a), *ctaid = get(Intr::Ctaid, a);
      if (!ctaid) {  // no other block along this axis can be told apart; still tid is not the global id
        continue;
      }
      Value* ntid = get(Intr::Ntid, a);
      if (!ntid || !tid) continue;
      for (Instruction* product : collect(f_, [&](Instruction& i) { return is_block_start(&i, ctaid, ntid); })) {
        SmallVector<User*, 8> users(product->users());
        for (User* u : users) replace_sum(cast<Instruction>(u), product, tid, a);
      }
    }
    remove_dead_sums();
  }

  void fold_constants() {
    for (int a = 0; a < 3; a++) {
      const uint32_t block = spec_.block[a], grid = spec_.grid[a];
      if (Value* v = get(Intr::Ntid, a); v && block) v->replaceAllUsesWith(b_.getInt32(block));
      if (Value* v = get(Intr::Nctaid, a); v && grid) v->replaceAllUsesWith(b_.getInt32(grid));
      const uint64_t max_block = block ? block : 1024, any = 1ull << 31;
      uint64_t extent = block && grid ? uint64_t(block) * grid : any;
      if (at_most_[a]) extent = std::min(extent, at_most_[a]);
      set_range(get(Intr::Tid, a), 0, max_block);
      set_range(get(Intr::Ntid, a), 1, max_block + 1);
      set_range(get(Intr::Ctaid, a), 0, grid ? grid : extent);
      set_range(get(Intr::Nctaid, a), 1, grid ? grid + 1 : extent + 1);
      set_range(gid_[a], 0, extent);
    }
    set_range(thread_, 0, 1024);
    for (auto it = value_.begin(); it != value_.end();) {
      auto* call = cast<Instruction>(it->second);
      if (call->use_empty()) call->eraseFromParent(), it = value_.erase(it);
      else ++it;
    }
  }

  // Does the kernel look at tid or ctaid other than through the global id?
  bool only_global() const {
    for (const auto& [key, v] : value_) {
      if (key.first == Intr::Tid || key.first == Intr::Ctaid) return false;
    }
    return !thread_ || thread_->use_empty();
  }

 private:
  Value* get(Intr id, int axis) const {
    auto it = value_.find({id, uint8_t(axis)});
    return it == value_.end() ? nullptr : it->second;
  }
  Value* get_or_add(Intr id, int axis) {
    Value*& v = value_[{id, uint8_t(axis)}];
    if (!v) {
      static constexpr const char* kNames[] = {"gw.tid.", "gw.ntid.", "gw.ctaid.", "gw.nctaid."};
      static_assert(int(Intr::Nctaid) - int(Intr::Tid) == 3 && int(Intr::Ntid) - int(Intr::Tid) == 1);
      const std::string name = std::string(kNames[int(id) - int(Intr::Tid)]) + char('x' + axis);
      auto* fn = cast<Function>(f_.getParent()->getOrInsertFunction(name, b_.getInt32Ty()).getCallee());
      fn->setDoesNotAccessMemory();
      fn->setDoesNotThrow();
      fn->setWillReturn();
      v = b_.CreateCall(fn);
    }
    return v;
  }

  // laneid = t % 32 and warpid = t / 32 with t the linear thread index; nwarpid = ceil(threads / 32).
  void lane_and_warp() {
    Value *lane = get(Intr::LaneId, 0), *warp = get(Intr::WarpId, 0), *warps = get(Intr::NWarpId, 0);
    if (lane || warp) {
      thread_ = b_.CreateCall(declare_tile_op(*f_.getParent(), TileOp::Thread));
      if (lane) lane->replaceAllUsesWith(b_.CreateAnd(thread_, 31));
      if (warp) warp->replaceAllUsesWith(b_.CreateLShr(thread_, 5));
    }
    if (warps) {
      Value* n = b_.CreateMul(b_.CreateMul(get_or_add(Intr::Ntid, 0), get_or_add(Intr::Ntid, 1)), get_or_add(Intr::Ntid, 2));
      warps->replaceAllUsesWith(b_.CreateLShr(b_.CreateAdd(n, b_.getInt32(31)), 5));
    }
    for (Intr id : {Intr::LaneId, Intr::WarpId, Intr::NWarpId}) {
      auto it = value_.find({id, uint8_t(0)});
      if (it != value_.end()) cast<Instruction>(it->second)->eraseFromParent(), value_.erase(it);
    }
  }

  static bool is_or_extends(Value* v, Value* of) { return v == of || match(v, m_ZExtOrSExt(m_Specific(of))); }
  static bool is_block_start(Value* v, Value* ctaid, Value* ntid) {
    Value *p, *q;
    if (!match(v, m_Mul(m_Value(p), m_Value(q)))) return false;
    return (is_or_extends(p, ctaid) && is_or_extends(q, ntid)) || (is_or_extends(q, ctaid) && is_or_extends(p, ntid));
  }

  // `sum` adds `part`, which is (an extension of) the block start. Finds the tid in the same tree of additions.
  void replace_sum(Instruction* sum, Value* part, Value* tid, int axis) {
    if (match(sum, m_ZExtOrSExt(m_Specific(part)))) {
      SmallVector<User*, 8> users(sum->users());
      for (User* u : users) replace_sum(cast<Instruction>(u), sum, tid, axis);
      return;
    }
    // Climb the tree of additions, collecting what is added to the block start, until the tid turns up.
    SmallVector<Value*, 4> rest;
    Value* below = part;
    for (Instruction* at = sum; at && at->getOpcode() == Instruction::Add; at = at->hasOneUse() ? dyn_cast<Instruction>(*at->user_begin()) : nullptr) {
      Value* other = at->getOperand(at->getOperand(0) == below ? 1 : 0);
      Value *p, *q;
      if (is_or_extends(other, tid)) {
        finish_sum(at, rest, axis);
        return;
      }
      if (match(other, m_Add(m_Value(p), m_Value(q))) && (is_or_extends(p, tid) || is_or_extends(q, tid))) {
        rest.push_back(is_or_extends(p, tid) ? q : p);
        finish_sum(at, rest, axis);
        return;
      }
      rest.push_back(other);
      below = at;
      if (rest.size() > 4) return;
    }
  }
  void finish_sum(Instruction* at, ArrayRef<Value*> rest, int axis) {
    if (!gid_[axis]) gid_[axis] = b_.CreateCall(declare_tile_op(*f_.getParent(), TileOp::Gid, axis));
    Builder b(at);
    Value* v = b.CreateZExt(gid_[axis], at->getType());  // global ids are below 2^31
    for (Value* r : rest) v = b.CreateAdd(v, r);
    at->replaceAllUsesWith(v);
  }
  // What finish_sum() leaves behind still uses tid and ctaid.
  void remove_dead_sums() {
    for (bool changed = true; changed;) {
      changed = false;
      for (Instruction* i : collect(f_, [&](Instruction& i) { return &i != anchor_ && isInstructionTriviallyDead(&i) && !is_position(intrinsic(i).id) && tile_op(i).op == TileOp::None; })) {
        i->eraseFromParent();
        changed = true;
      }
    }
  }

  void set_range(Value* v, uint64_t lo, uint64_t hi) {
    if (!v || hi > (1ull << 31)) hi = 1ull << 31;
    if (v && lo + 1 <= hi) cast<Instruction>(v)->setMetadata(LLVMContext::MD_range, MDBuilder(f_.getContext()).createRange(APInt(32, lo), APInt(32, hi)));
  }

  Function& f_;
  const jit::CompileSpec& spec_;
  Builder b_;
  Instruction* anchor_ = nullptr;  // new instructions go in front of this one, which stays while others are erased
  std::map<std::pair<Intr, uint8_t>, Value*> value_;
  CallInst* gid_[3] = {nullptr, nullptr, nullptr};
  CallInst* thread_ = nullptr;
  uint64_t at_most_[3] = {0, 0, 0};
};

// ---- loops --------------------------------------------------------------------------------------------------------------------------------------------------

// Unrolls loops with constant trip counts completely, outer loops first, so that the trip counts of inner ones become constant.
struct UnrollFully : PassInfoMixin<UnrollFully> {
  size_t budget;
  bool* changed;
  UnrollFully(size_t budget, bool* changed) : budget(budget), changed(changed) {}

  PreservedAnalyses run(Function& f, FunctionAnalysisManager& am) {
    auto& loops = am.getResult<LoopAnalysis>(f);
    auto& scev = am.getResult<ScalarEvolutionAnalysis>(f);
    auto& dt = am.getResult<DominatorTreeAnalysis>(f);
    auto& ac = am.getResult<AssumptionAnalysis>(f);
    auto& tti = am.getResult<TargetIRAnalysis>(f);
    auto& ore = am.getResult<OptimizationRemarkEmitterAnalysis>(f);
    for (Loop* l : loops.getTopLevelLoops()) {
      const unsigned trips = scev.getSmallConstantTripCount(l);
      size_t size = 0;
      for (BasicBlock* bb : l->blocks()) size += bb->size();
      if (!trips || trips * size > budget) continue;
      UnrollLoopOptions o;
      o.Count = trips;
      o.Force = true;
      o.Runtime = false;
      o.AllowExpensiveTripCount = false;
      o.UnrollRemainder = false;
      o.ForgetAllSCEV = true;
      if (UnrollLoop(l, o, &loops, &scev, &dt, &ac, &tti, &ore, true) == LoopUnrollResult::Unmodified) continue;
      *changed = true;
      return PreservedAnalyses::none();  // the loop structure is stale: start over
    }
    return PreservedAnalyses::all();
  }
};

void unroll_fully(Function& f, size_t budget, PassRunner& passes) {
  for (int round = 0; round < 64; round++) {
    bool changed = false;
    passes.run(f, [&](FunctionPassManager& p) {
      p.addPass(LoopSimplifyPass());
      p.addPass(LCSSAPass());
      p.addPass(UnrollFully(budget, &changed));
      p.addPass(SCCPPass());
      p.addPass(SimplifyCFGPass());
      p.addPass(InstCombinePass());
      p.addPass(EarlyCSEPass(false));
    });
    if (!changed) return;
  }
}

void add_licm(FunctionPassManager& p) { p.addPass(createFunctionToLoopPassAdaptor(LICMPass(LICMOptions()), true, true)); }

void clean_up(Function& f, int effort, PassRunner& passes) {
  passes.run(f, [&](FunctionPassManager& p) {
    p.addPass(SROAPass(SROAOptions::ModifyCFG));
    p.addPass(EarlyCSEPass(true));
    p.addPass(InstCombinePass());
    p.addPass(SimplifyCFGPass());
    if (effort >= 1) {
      p.addPass(CorrelatedValuePropagationPass());
      add_licm(p);
      p.addPass(createFunctionToLoopPassAdaptor(IndVarSimplifyPass()));
      p.addPass(CorrelatedValuePropagationPass());  // PTX has no nsw or nuw: derive them from the ranges of positions and constants
      p.addPass(InstCombinePass());
      p.addPass(EarlyCSEPass(true));
      p.addPass(SimplifyCFGPass());
    }
    p.addPass(ADCEPass());
  });
}

// Threads that wait for each other: every loop gives way to the other threads of the block now and then.
void insert_yields(Function& f, PassRunner& passes) {
  finish_cfg(f, passes);  // now every cycle is a loop with one latch
  DominatorTree dt(f);
  LoopInfo loops(dt);
  SmallVector<BasicBlock*, 8> latches;
  for (const Loop* l : loops.getLoopsInPreorder()) latches.push_back(l->getLoopLatch());
  Builder b(f.getContext());
  for (BasicBlock* latch : latches) {
    b.SetInsertPoint(&f.getEntryBlock(), f.getEntryBlock().begin());
    AllocaInst* rounds = b.CreateAlloca(b.getInt32Ty(), nullptr, "rounds");
    b.SetInsertPoint(f.getEntryBlock().getTerminator());
    b.CreateStore(b.getInt32(0), rounds);
    b.SetInsertPoint(latch->getTerminator());
    Value* n = b.CreateAdd(b.CreateLoad(b.getInt32Ty(), rounds), b.getInt32(1));
    b.CreateStore(n, rounds);
    Value* often = b.CreateICmpEQ(b.CreateAnd(n, b.getInt32(31)), b.getInt32(0));
    Instruction* rare = SplitBlockAndInsertIfThen(often, latch->getTerminator(), false);
    b.SetInsertPoint(rare);
    b.CreateCall(declare_tile_op(*f.getParent(), TileOp::Yield));
  }
}

// Cache blocking: loops that all threads of the launch run equally often stop after every `strip` iterations, so that the tiles of a call can go through the
// same part of the data one after the other. Only the outermost loops, and only if they read memory.
void insert_strips(Function& f, int strip, PassRunner& passes) {
  finish_cfg(f, passes);
  TargetLibraryInfoImpl library{Triple(f.getParent()->getTargetTriple())};
  TargetLibraryInfo tli(library);
  AssumptionCache ac(f);
  DominatorTree dt(f);
  LoopInfo loops(dt);
  ScalarEvolution se(f, tli, ac, dt, loops);
  SmallVector<Loop*, 4> chosen;
  for (Loop* l : loops) {
    if (l->getExitingBlock() != l->getLoopLatch()) continue;  // also if there are several
    const SCEV* trips = se.getBackedgeTakenCount(l);
    if (isa<SCEVCouldNotCompute>(trips)) continue;
    const bool same_everywhere = !SCEVExprContains(trips, [](const SCEV* s) { const auto* u = dyn_cast<SCEVUnknown>(s); return u && !launch_invariant(u->getValue()); });
    const bool reads = any_of(l->blocks(), [](const BasicBlock* bb) { return any_of(*bb, [](const Instruction& i) { return isa<LoadInst>(i); }); });
    if (same_everywhere && reads && se.getSmallConstantMaxTripCount(l) - 1 >= unsigned(strip)) chosen.push_back(l);  // 0: not known
  }
  // Every strip needs code of its own for the way behind it. A kernel with many loops in a row is not one that a strip makes fast.
  if (chosen.size() > 2) return;
  for (Loop* l : chosen) {
    BasicBlock *header = l->getHeader(), *latch = l->getLoopLatch(), *before = l->getLoopPreheader();
    BasicBlock* back = SplitEdge(latch, header, &dt, &loops);
    Builder b(&header->front());
    PHINode* n = b.CreatePHI(b.getInt32Ty(), 2, "strip");
    b.SetInsertPoint(back->getTerminator());
    Value* next = b.CreateAdd(n, b.getInt32(1));
    n->addIncoming(b.getInt32(0), before);
    n->addIncoming(next, back);
    Value* full = b.CreateICmpEQ(next, b.getInt32(strip));
    Instruction* stop = SplitBlockAndInsertIfThen(full, back->getTerminator(), false);
    b.SetInsertPoint(stop);
    b.CreateCall(declare_tile_op(*f.getParent(), TileOp::Strip));
    // Count from 0 again.
    BasicBlock* end = n->getIncomingBlock(1);
    b.SetInsertPoint(end->getTerminator());
    n->setIncomingValue(1, b.CreateSelect(full, b.getInt32(0), next));
  }
}

// Barriers and strips end their block.
void split_after(Function& f, function_ref<bool(const Instruction&)> match) {
  for (Instruction* i : collect(f, match)) SplitBlock(i->getParent(), i->getNextNode());
}

// The vectoriser may treat an index that is used only for addresses as if it did not wrap (see shape.h). An extension that is used both for addresses and as
// data gets a copy for the addresses.
void split_address_uses(Function& f) {
  for (Instruction* e : collect(f, [](Instruction& i) { return isa<SExtInst>(i) || isa<ZExtInst>(i); })) {
    SmallVector<Use*, 4> addresses;
    unsigned uses = 0;
    for (Use& u : e->uses()) uses++, address_use(u) ? addresses.push_back(&u) : void();
    if (addresses.empty() || addresses.size() == uses) continue;
    Instruction* copy = e->clone();
    copy->insertAfter(e);
    for (Use* u : addresses) u->set(copy);
  }
}

}  // namespace

void hide_half_constants(Function& f) {
  DenseMap<Constant*, Value*> hidden;
  auto hide = [&](Constant* c) -> Value* {
    Constant* one = c->getType()->isVectorTy() ? c->getSplatValue() : c;
    auto* number = dyn_cast_or_null<ConstantFP>(one);
    if (!number || !number->getType()->isHalfTy() || number->isNullValue()) return nullptr;
    Value*& v = hidden[c];
    if (v) return v;
    BasicBlock& entry = f.getEntryBlock();
    Builder b(&entry, entry.getFirstNonPHIOrDbgOrAlloca());
    Type* i32 = b.getInt32Ty();
    CallInst* bits = b.CreateCall(InlineAsm::get(FunctionType::get(i32, {i32}, false), "", "=r,0", false), {b.getInt32(uint32_t(number->getValueAPF().bitcastToAPInt().getZExtValue()))});
    bits->setAttributes(AttributeList::get(b.getContext(), AttributeList::FunctionIndex,
                                           AttrBuilder(b.getContext()).addMemoryAttr(MemoryEffects::none()).addAttribute(Attribute::NoUnwind).addAttribute(Attribute::WillReturn)));
    v = b.CreateBitCast(b.CreateTrunc(bits, b.getInt16Ty()), b.getHalfTy());
    if (auto* t = dyn_cast<FixedVectorType>(c->getType())) v = b.CreateVectorSplat(t->getNumElements(), v);
    return v;
  };
  for (Instruction* i : collect(f, [](Instruction& i) { return !i.getType()->isVoidTy() || isa<StoreInst>(i) || isa<CallInst>(i); })) {
    for (Use& u : i->operands()) if (auto* c = dyn_cast<Constant>(u.get())) if (Value* v = hide(c)) u.set(v);
  }
}

void finish_cfg(Function& f, PassRunner& passes) {
  EliminateUnreachableBlocks(f);  // some passes leave them behind
  passes.run(f, [](FunctionPassManager& p) {
    p.addPass(LowerSwitchPass());
    p.addPass(UnifyFunctionExitNodesPass());
    p.addPass(FixIrreduciblePass());
  });
  for (BasicBlock& bb : f) {
    if (isa<ReturnInst>(bb.getTerminator()) && !isa<ReturnInst>(bb.front())) {
      SplitBlock(&bb, bb.getTerminator());
      break;
    }
  }
  passes.run(f, [](FunctionPassManager& p) {
    p.addPass(LoopSimplifyPass());
    p.addPass(LCSSAPass());
  });
}

PreparedKernel prepare(Function& f, const KernelInfo& info, const jit::CompileSpec& spec, const PrepareOptions& options, PassRunner& passes) {
  PreparedKernel k;
  k.f = &f;

  // Attributes of the scalar kernel describe the scalar kernel.
  f.removeFnAttr("target-cpu");
  f.removeFnAttr("target-features");
  f.removeFnAttr("tune-cpu");

  fuse_contractible(f);
  lower_thread_ends(f);
  lower_memory_intrinsics(f);
  resolve_address_spaces(f);
  if (has_vector_values(f)) {
    ScalarizerPassOptions o;
    o.ScalarizeLoadStore = true;
    passes.run(f, [&](FunctionPassManager& p) { p.addPass(ScalarizerPass(o)); p.addPass(EarlyCSEPass(false)); });
    if (has_vector_values(f)) refuse("vector value in scalar code");
  }
  take_aggregates_apart(f);
  apply_guards(f, info, spec, &k.guards);

  {
    Positions positions(f, spec, &k.guards);
    positions.hoist();
    if (options.fold_grid && info.free_iteration_space()) positions.fold_global_ids();
    positions.fold_constants();
    k.grid_space = options.fold_grid && info.free_iteration_space() && positions.only_global();
  }

  if (options.vectorise) {
    const bool clip = options.clip && k.grid_space;
    if (clip) clip_guards(f);  // before InstCombine merges the comparisons of a guard
    const bool may_split = options.split_rows && k.grid_space;
    k.split_rows = may_split && split_linear_index(f);
    if (k.split_rows && clip) clip_guards(f);
    clean_up(f, spec.effort, passes);
    if (may_split && !k.split_rows && split_linear_index(f)) {  // some divisions can be seen only now
      k.split_rows = true;
      if (clip) clip_guards(f);
      clean_up(f, spec.effort, passes);
    }
    if (clip) clip_guards(f);
    if (options.unroll_budget) unroll_fully(f, options.unroll_budget, passes);
    if (options.strip && k.grid_space) insert_strips(f, options.strip, passes);
  } else {
    if (info.may_spin) insert_yields(f, passes);
    clean_up(f, 0, passes);
  }

  for (Instruction& i : instructions(f)) {
    const ir::IntrInfo what = intrinsic(i);
    k.has_barrier |= is_barrier(i);
    k.uses_dynamic_shared |= what.id == Intr::DynShared || what.id == Intr::SharedSize;
    k.has_warp_ops |= is_warp_op(i);
    k.has_strips |= tile_op(i).op == TileOp::Strip;
    k.has_fp |= i.getType()->isFPOrFPVectorTy() || any_of(i.operands(), [](const Value* o) { return o->getType()->isFPOrFPVectorTy(); });
  }
  split_after(f, [&](const Instruction& i) { return is_barrier(i) || tile_op(i).op == TileOp::Strip || (!options.vectorise && (is_warp_op(i) || tile_op(i).op == TileOp::Yield)); });
  finish_cfg(f, passes);
  split_address_uses(f);
  return k;
}

// ---- launch constants -------------------------------------------------------------------------------------------------------------------------------------

Value* load_launch_constant(Builder& b, ir::IntrInfo what, Value* launch) {
  Type* i32 = b.getInt32Ty();
  auto u32 = [&](uint64_t offset, const char* name) { return load_invariant(b, i32, launch, offset, name); };
  switch (what.id) {
    case Intr::Ntid: return u32(offsetof(GwLaunch, block) + 4 * what.axis, "ntid");
    case Intr::Nctaid: return u32(offsetof(GwLaunch, grid) + 4 * what.axis, "nctaid");
    case Intr::DynShared: return u32(offsetof(GwLaunch, dynamic_shared), "dynshared");
    case Intr::SharedSize: return b.CreateZExt(u32(offsetof(GwLaunch, shared_bytes), "sharedsize"), b.getInt64Ty());
    case Intr::GridId: return load_invariant(b, b.getInt64Ty(), launch, offsetof(GwLaunch, grid_id), "gridid");
    default: return nullptr;
  }
}

bool may_read_own_stores(const Function& f) {
  auto names = [](const Instruction& i, unsigned kind) {
    SmallPtrSet<const Metadata*, 4> set;
    if (const MDNode* n = i.getMetadata(kind)) for (const MDOperand& o : n->operands()) set.insert(o.get());
    return set;
  };
  SmallVector<const Instruction*, 8> loads, stores;
  for (const Instruction& i : instructions(f)) {
    const Value* p = getLoadStorePointerOperand(&i);
    const bool atomic = isa<AtomicRMWInst>(i) || isa<AtomicCmpXchgInst>(i);
    if (atomic) p = i.getOperand(0);
    if (!p) {
      if (i.mayWriteToMemory() && i.mayReadFromMemory() && !is_barrier(i) && !is_warp_op(i) && tile_op(i).op == TileOp::None) return true;
      continue;
    }
    const Value* root = getUnderlyingObject(p, 0);
    if (root == f.getArg(0) || root == f.getArg(1) || isa<AllocaInst>(root)) continue;  // a parameter, shared or private memory
    if (isa<GlobalVariable>(root) && cast<GlobalVariable>(root)->isConstant()) continue;
    if (atomic || isa<LoadInst>(i)) loads.push_back(&i);
    if (atomic || isa<StoreInst>(i)) stores.push_back(&i);
  }
  return any_of(loads, [&](const Instruction* l) {
    const auto apart = names(*l, LLVMContext::MD_noalias);
    return any_of(stores, [&](const Instruction* s) {
      const auto scope = names(*s, LLVMContext::MD_alias_scope);
      return scope.empty() || !all_of(scope, [&](const Metadata* m) { return apart.contains(m); });
    });
  });
}

bool launch_invariant(const Value* v) {
  if (isa<Constant>(v)) return true;
  const auto* i = dyn_cast<Instruction>(v);
  if (!i) return isa<Argument>(v) && cast<Argument>(v)->getArgNo() == 0;
  const ir::IntrInfo what = intrinsic(*i);
  switch (what.id) {
    case Intr::Ntid: case Intr::Nctaid: case Intr::DynShared: case Intr::SharedSize: case Intr::GridId: return true;
    case Intr::None: break;
    default: return false;
  }
  if (const auto* l = dyn_cast<LoadInst>(i)) return l->hasMetadata(LLVMContext::MD_invariant_load) && !l->isVolatile() && launch_invariant(l->getPointerOperand());
  if (isa<PHINode>(i) || i->mayReadOrWriteMemory() || i->isTerminator() || isa<AllocaInst>(i)) return false;
  if (isa<CallInst>(i) && !isa<IntrinsicInst>(i)) return false;
  // It may be computed where the kernel has not yet found out that the divisor is zero.
  if (i->isIntDivRem()) {
    const Value* by = i->getOperand(1);
    const auto* c = dyn_cast<ConstantInt>(by);
    const bool is_signed = i->getOpcode() == Instruction::SDiv || i->getOpcode() == Instruction::SRem;
    if (c ? c->isZero() || c->isMinusOne() : is_signed || !isKnownNonZero(by, i->getModule()->getDataLayout())) return false;
  }
  return all_of(i->operands(), [](const Value* o) { return isa<Function>(o) || launch_invariant(o); });
}

Value* rebuild_invariant(Builder& b, Value* v, Value* launch, Value* params) {
  if (isa<Constant>(v)) return v;
  if (isa<Argument>(v)) return params;
  auto* i = cast<Instruction>(v);
  if (Value* c = load_launch_constant(b, intrinsic(*i), launch)) return c;
  Instruction* copy = i->clone();
  for (Use& u : copy->operands()) if (!isa<Constant>(u)) u.set(rebuild_invariant(b, u, launch, params));
  if (isa<LoadInst>(copy)) copy->setMetadata(LLVMContext::MD_range, nullptr);
  return b.Insert(copy, i->getName());
}

// ---- private memory ------------------------------------------------------------------------------------------------------------------------------------------

namespace {

// Offsets of addresses inside one private array, for all values derived from its alloca.
class PrivateArray {
 public:
  explicit PrivateArray(AllocaInst* a) : alloca_(a), i64_(Type::getInt64Ty(a->getContext())), dl_(a->getModule()->getDataLayout()) {}

  // True if every use is a load or store of one size, reached through address arithmetic that is understood.
  bool regular() {
    SmallVector<Value*, 8> work{alloca_};
    while (!work.empty()) {
      Value* v = work.pop_back_val();
      if (!derived_.insert(v).second) continue;
      for (Use& u : v->uses()) {
        auto* i = cast<Instruction>(u.getUser());
        if (auto* s = dyn_cast<StoreInst>(i)) {
          if (u.getOperandNo() != StoreInst::getPointerOperandIndex() || !same_size(s->getValueOperand()->getType())) return false;
          accesses_.push_back(i);
        } else if (auto* l = dyn_cast<LoadInst>(i)) {
          if (!same_size(l->getType())) return false;
          accesses_.push_back(i);
        } else if (auto* c = dyn_cast<IntrinsicInst>(i); c && c->isLifetimeStartOrEnd()) {
          continue;
        } else if (auto* g = dyn_cast<GetElementPtrInst>(i)) {
          if (u.getOperandNo() != 0) return false;
          work.push_back(g);
        } else if (isa<PtrToIntInst>(i) || isa<IntToPtrInst>(i)) {
          if (dl_.getTypeSizeInBits(i->getType()) != 64) return false;
          work.push_back(i);
        } else if (i->getOpcode() == Instruction::Add && i->getType()->isIntegerTy(64)) {
          work.push_back(i);
        } else {
          return false;  // compared, stored, passed on, merged with another address
        }
      }
    }
    for (Value* v : derived_) {  // a sum of two private addresses is not an address
      if (auto* i = dyn_cast<Instruction>(v); i && i->getOpcode() == Instruction::Add && derived_.count(i->getOperand(0)) && derived_.count(i->getOperand(1))) return false;
    }
    return size_ != 0;
  }

  // element of thread `lane` at offset o: base + o * threads + lane * size
  void interleave(Value* base, Value* lane, uint64_t threads) {
    for (Instruction* i : accesses_) {
      const unsigned op = isa<LoadInst>(i) ? LoadInst::getPointerOperandIndex() : StoreInst::getPointerOperandIndex();
      Value* o = offset(i->getOperand(op));
      Builder b(i);
      Value* row = b.CreateGEP(b.getInt8Ty(), base, b.CreateMul(o, b.getInt64(threads)));
      i->setOperand(op, b.CreateGEP(b.getInt8Ty(), row, b.CreateMul(b.CreateZExt(lane, i64_), b.getInt64(size_))));
    }
  }

 private:
  bool same_size(Type* t) {
    const uint64_t s = dl_.getTypeStoreSize(t);
    if (!size_) size_ = s;
    return s == size_;
  }
  Value* offset(Value* v) {
    if (v == alloca_) return ConstantInt::get(i64_, 0);
    if (auto it = offset_.find(v); it != offset_.end()) return it->second;
    auto* i = cast<Instruction>(v);
    Builder b(i);
    Value* o = nullptr;
    if (auto* g = dyn_cast<GetElementPtrInst>(i)) {
      Value* zero = Constant::getNullValue(g->getType());
      Value* from_zero = b.CreateGEP(g->getSourceElementType(), zero, SmallVector<Value*, 4>(g->indices()));
      o = b.CreateAdd(offset(g->getPointerOperand()), b.CreatePtrToInt(from_zero, i64_));
    } else if (i->getOpcode() == Instruction::Add) {
      const int from = derived_.count(i->getOperand(0)) ? 0 : 1;
      o = b.CreateAdd(offset(i->getOperand(from)), i->getOperand(1 - from));
    } else {
      o = offset(i->getOperand(0));
    }
    return offset_[v] = o;
  }

  AllocaInst* alloca_;
  Type* i64_;
  const DataLayout& dl_;
  uint64_t size_ = 0;
  SmallPtrSet<Value*, 16> derived_;
  SmallVector<Instruction*, 16> accesses_;
  DenseMap<Value*, Value*> offset_;
};

}  // namespace

uint64_t lay_out_private_memory(Function& f, int threads) {
  Module& m = *f.getParent();
  const DataLayout& dl = m.getDataLayout();
  uint64_t used = 0;
  auto arrays = collect(f, [](Instruction& i) { return isa<AllocaInst>(i); });
  if (arrays.empty()) return 0;
  BasicBlock& entry = f.getEntryBlock();
  Builder b(&entry, entry.getFirstNonPHIOrDbgOrAlloca());
  Value* base = b.CreateCall(declare_tile_op(m, TileOp::Private));
  Value* lane = b.CreateCall(declare_tile_op(m, TileOp::Lane));
  for (Instruction* i : arrays) {
    auto* a = cast<AllocaInst>(i);
    for (User* u : make_early_inc_range(a->users())) {
      if (auto* c = dyn_cast<IntrinsicInst>(u); c && c->isLifetimeStartOrEnd()) c->eraseFromParent();
    }
    if (a->use_empty()) { a->eraseFromParent(); continue; }
    const auto* count = dyn_cast<ConstantInt>(a->getArraySize());
    if (!count) refuse("private array of variable size");
    const uint64_t align = std::max<uint64_t>(a->getAlign().value(), 16);
    const uint64_t bytes = alignTo(dl.getTypeAllocSize(a->getAllocatedType()) * count->getZExtValue(), align);
    used = alignTo(used, std::max<uint64_t>(align, 64));
    Value* start = b.CreateConstGEP1_64(b.getInt8Ty(), base, used);
    used += bytes * threads;
    PrivateArray array(a);
    if (array.regular()) {
      array.interleave(start, lane, threads);
      a->replaceAllUsesWith(PoisonValue::get(a->getType()));  // only address arithmetic without uses is left
    } else {
      a->replaceAllUsesWith(b.CreateGEP(b.getInt8Ty(), start, b.CreateMul(b.CreateZExt(lane, b.getInt64Ty()), b.getInt64(bytes))));
    }
    a->eraseFromParent();
  }
  return alignTo(used, 64);
}

}  // namespace gw::vec
