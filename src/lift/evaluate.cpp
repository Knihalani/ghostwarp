// The symbolic evaluator, see evaluate.h.
#include "lift/evaluate.h"

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/PostOrderIterator.h>
#include <llvm/Analysis/LoopInfo.h>
#include <llvm/Analysis/PostDominators.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/GetElementPtrTypeIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <set>

#include "base/kernel_ir.h"
#include "lift/effects.h"
#include "lift/evaluate_internal.h"
#include "lift/scalar.h"

namespace gw::lift {

using namespace llvm;

namespace {

// The integer expression inside its Kind::Int node, if it is a single one.
E inner(E e) {
  if (e->k == Kind::Int)
    if (const E a = sole_atom(e->p)) return a;
  return e;
}
std::vector<E> conditions_of(E e) {
  std::vector<E> v;
  conjuncts(e, v);
  return v;
}
bool contains(const std::vector<E>& v, E e) { return std::find(v.begin(), v.end(), e) != v.end(); }

StepOp atomic_step(AtomicRMWInst::BinOp op) {
  switch (op) {
    case AtomicRMWInst::Add: return StepOp::IAdd;
    case AtomicRMWInst::FAdd: return StepOp::Add;
    case AtomicRMWInst::Min: return StepOp::IMin;
    case AtomicRMWInst::Max: return StepOp::IMax;
    case AtomicRMWInst::UMin: return StepOp::UMin;
    case AtomicRMWInst::UMax: return StepOp::UMax;
    case AtomicRMWInst::And: return StepOp::IAnd;
    case AtomicRMWInst::Or: return StepOp::IOr;
    case AtomicRMWInst::Xor: return StepOp::IXor;
    default: throw Refusal("an atomic operation that is not modelled");
  }
}

// Every value is an expression over thread ids, loop counters and the memory before the launch; every store becomes an Effect. A loop body is evaluated twice:
// a trial finds out which carried values are linear in the counter, then the real run records effects, and close_loop() turns both into closed forms. Barriers
// count phases: a load sees the stores of all threads in earlier phases.
class Evaluator {
 public:
  Evaluator(Function& F, const KernelInfo& info, const GwLaunch& launch, const uint64_t* slots, Summary& out)
      : F(F), info(info), launch(launch), slots(slots), out(out), layout(F.getParent()->getDataLayout()), dominators(F), loop_info(dominators),
        post_dominators(F), order(&F) {}
  void run();

 private:
  // One loop-carried variable.
  struct Carried {
    PHINode* phi = nullptr;
    E init = nullptr, ph = nullptr, step = nullptr;  // before the loop, at the start of a round (a placeholder), at its end
    bool linear = false;                             // init + round * increment
    Poly increment;
    bool fold = false;                               // or an accumulation:
    std::vector<Step> steps;
  };
  using Edges = std::map<std::pair<BasicBlock*, BasicBlock*>, E>;  // condition under which control takes an edge

  E value(Value* v);
  E slot_value(int source, int index, int64_t offset, Ty ty);
  E load(const Poly& address, Ty ty, const std::vector<Effect>& stores, size_t from);
  E forwarded(const Effect& store, bool shared, const Poly& offset, Ty ty, bool& hit);
  E look_up_again(E v, const std::vector<Effect>& stores, size_t from);
  void store(const Poly& address, E v, E pred, Effect::Kind kind, StepOp op);
  E call(CallInst* C, E pred);
  E address_of(GetElementPtrInst* g);
  E compute(Instruction& I, E pred);
  void step_over(Instruction& I, E pred);

  std::vector<BasicBlock*> blocks_of(Loop* L);
  E entry_condition(BasicBlock* B, Loop* L, const std::vector<std::pair<BasicBlock*, E>>& in, const std::map<BasicBlock*, E>& reached);
  E joined(PHINode& phi, const std::vector<std::pair<BasicBlock*, E>>& in, E pred);
  void region(Loop* L, Edges& edges);
  void loop(Loop* L, E pred, Edges& edges);

  void start_round(Carried& c);
  void find_linear(std::vector<Carried>& carried, BasicBlock* latch, int t);
  Poly rounds_until_exit(Loop* L, int t);
  void read_accumulations(std::vector<Carried>& carried, BasicBlock* latch);
  void check_loads(Loop* L, const std::vector<Carried>& carried, const std::vector<Effect>& body);
  E after_rounds(const std::vector<Carried>& all, size_t which, int t, const Poly& rounds);
  E at_round(E v, const std::vector<Carried>& all, int t, const Poly& round);
  void close_effect(Effect& e, const std::vector<Effect>& body, size_t index, const std::vector<Carried>& all, int t, const Poly& rounds);
  bool disjoint_rounds(const Effect& a, const Poly& address, int bytes);

  Function& F;
  const KernelInfo& info;
  const GwLaunch& launch;
  const uint64_t* slots;
  Summary& out;
  const DataLayout& layout;
  DominatorTree dominators;
  LoopInfo loop_info;
  PostDominatorTree post_dominators;
  ReversePostOrderTraversal<Function*> order;

  DenseMap<Value*, E> env;
  std::set<PHINode*> exit_values;        // phis behind a loop: closed by loop(), not joined by region()
  std::vector<Effect> effects;
  size_t region_start = 0;               // effects before this one belong to code around the loop being evaluated
  std::vector<int> open;                 // counters of the loops around the current place: the same round for all accesses that are compared
  bool trial = false;                    // no effects, and unknown conditions are allowed
  int phase = 0, sequence = 0;
  int params = 0, shared = 0;
  std::map<int, int> buffers, variables;  // slot -> Base symbol, module variable -> Block symbol
  Poly tid[3], ctaid[3];

  // Values that depend on the same carried variables get the same counter, so that they are recognisably parts of one recurrence.
  struct Recurrence {
    int t;
    Poly rounds;
    std::vector<size_t> states;
    int counter;
  };
  std::vector<Recurrence> recurrences;
};

// ---- values ---------------------------------------------------------------------------------------------------------------------------------------

E Evaluator::value(Value* v) {
  if (const auto it = env.find(v); it != env.end()) return it->second;
  E r = nullptr;
  if (const auto* a = dyn_cast<Argument>(v)) r = make_int(symbol(a->getArgNo() ? shared : params), Ty::I64);
  else if (const auto* g = dyn_cast<GlobalVariable>(v)) {
    const auto name = std::find(info.globals.begin(), info.globals.end(), g->getName().str());
    if (name == info.globals.end()) throw Refusal("module variable @" + g->getName().str());
    const int index = int(name - info.globals.begin());
    auto [it, added] = variables.try_emplace(index, 0);
    if (added) {
      it->second = new_symbol(SymbolKind::Block, "@" + *name, kLowestAddress, kHighestAddress - 1);
      ctx->symbols[size_t(it->second)].axis = index;
    }
    r = make_int(symbol(it->second), Ty::I64);
  } else if (const auto* c = dyn_cast<ConstantExpr>(v); c && c->getOpcode() == Instruction::GetElementPtr) {
    APInt offset(64, 0);
    Value* base = v->stripAndAccumulateConstantOffsets(layout, offset, true);
    if (base == v) throw Refusal("constant expression");
    r = make_int(poly_of(value(base)) + constant(offset.getSExtValue()), Ty::I64);
  } else if (const auto* k = dyn_cast<Constant>(v)) r = constant_value(k);
  else throw Refusal("use of a value that was not evaluated");
  env[v] = r;
  return r;
}

// A parameter or a constant field: a number, or the address of a buffer.
E Evaluator::slot_value(int source, int index, int64_t offset, Ty ty) {
  for (size_t i = 0; i < info.slots.size(); i++) {
    const Slot& s = info.slots[i];
    if (s.source != source || (source == Slot::Const && s.index != index) || int64_t(s.offset) != offset || int(s.size) != std::max(1, bits_of(ty) / 8)) continue;
    if (s.kind == ParamKind::Pointer && slots[i] >= kLowestAddress && slots[i] < kHighestAddress) {
      auto [it, added] = buffers.try_emplace(int(i), 0);
      if (added) {
        it->second = new_symbol(SymbolKind::Base, "p" + std::to_string(i), kLowestAddress, kHighestAddress - 1);
        ctx->symbols[size_t(it->second)].axis = int(i);
      }
      return make_int(symbol(it->second), Ty::I64);
    }
    const uint64_t v = slots[i];
    switch (ty) {
      case Ty::I1: return v & 1 ? make_true() : make_false();
      case Ty::F16: return make_unknown(ty, "half-precision parameter");
      case Ty::F32: return std::isnan(std::bit_cast<float>(uint32_t(v))) ? make_unknown(ty, "NaN parameter") : make_float(std::bit_cast<float>(uint32_t(v)), ty);
      case Ty::F64: return std::isnan(std::bit_cast<double>(v)) ? make_unknown(ty, "NaN parameter") : make_float(std::bit_cast<double>(v), ty);
      default: return make_int(constant(sign_extended(int64_t(v), bits_of(ty))), ty);
    }
  }
  return make_unknown(ty, source == Slot::Param ? "a parameter that is read in parts or by index" : "contents of a module variable");
}

// ---- memory ---------------------------------------------------------------------------------------------------------------------------------------

// The value that `store` left in the cell at `offset`. hit = false: it did not touch the cell. Unknown: cannot tell, or not allowed.
E Evaluator::forwarded(const Effect& store, bool is_shared, const Poly& offset, Ty ty, bool& hit) {
  const int bytes = bits_of(ty) / 8, stored_bytes = size_of(store.val);
  hit = !(!is_shared && disjoint(store.addr, stored_bytes, offset, bytes));
  if (!hit) return nullptr;
  if (store.kind == Effect::Atomic) return make_unknown(ty, "load of a cell that is updated atomically");
  Poly address = store.addr;
  E v = store.val, pred = store.pred;
  std::vector<Dim> writers = store.loops;
  int local[3] = {};  // shared memory: any thread of the block may have been the writer
  if (is_shared) {
    Substitution s;
    for (int a = 0; a < 3; a++) {
      local[a] = new_symbol(SymbolKind::Free, "l" + std::to_string(a), 0, Int128(launch.block[a]) - 1);
      s.symbols[out.gid[a]] = ctaid[a] * int64_t(launch.block[a]) + symbol(local[a]);
    }
    address = substitute(address, s);
    v = substitute(v, s);
    pred = substitute(pred, s);
    for (Dim& d : writers) d.T = substitute(d.T, s);
    for (int a = 0; a < 3; a++) writers.push_back({local[a], constant(int64_t(launch.block[a]))});
  }
  std::map<int, Poly> writer;
  if (bits_of(store.ty) != bits_of(ty) || !solve_store(address, writers, offset, bytes, writer)) {
    hit = !(is_shared && disjoint(address, stored_bytes, offset, bytes));
    return hit ? make_unknown(ty, "a load that may read what an earlier store wrote") : nullptr;
  }
  Substitution s;
  s.symbols = writer;
  for (E c : conditions_of(substitute(pred, s)))
    if (!contains(ctx->path, c)) return make_unknown(ty, "load of a cell that is written conditionally");
  if (is_shared) {
    bool own = true;
    for (int a = 0; a < 3; a++) own = own && writer[local[a]] == tid[a];
    if (!own && store.phase >= phase) return make_unknown(ty, "load of another thread's store without a barrier in between");
  }
  v = substitute(v, s);
  if (v->ty == ty) return v;
  if (is_float(ty) && !is_float(v->ty)) return make_op(Op::BitsFloat, ty, {v});
  if (!is_float(ty) && is_float(v->ty)) return as_integer(make_op(Op::FloatBits, ty, {v}));
  return make_unknown(ty, "load of another type than was stored");
}
// What a load sees: the store that wrote the cell, if it can be solved for exactly; the memory before the launch, if no store can have touched the cell.
E Evaluator::load(const Poly& address, Ty ty, const std::vector<Effect>& stores, size_t from) {
  Poly offset;
  const int base = split_address(address, offset), bytes = bits_of(ty) / 8;
  if (base == shared) {
    const Bounds b = range(offset);
    if (b.lo < 0 || b.hi + bytes > launch.shared_bytes) return make_unknown(ty, "shared memory access that may be out of bounds");
  }
  for (size_t i = stores.size(); i-- > from;) {
    if (stores[i].base != base) continue;
    bool hit;
    if (const E v = forwarded(stores[i], base == shared, offset, ty, hit); hit) return v;
  }
  return as_integer(make_load(address, ty));
}
// A load in the closed form of a loop stands for the memory before the loop. Resolves it with the stores in front of the loop.
E Evaluator::look_up_again(E v, const std::vector<Effect>& stores, size_t from) {
  if (stores.size() == from) return v;
  Substitution s;
  for (E l : loads_in(v)) {
    const E now = load(l->p, l->ty, stores, from);
    if (is_unknown(now)) return now;
    if (inner(now) != l) s.values[l] = now;
  }
  return s.values.empty() ? v : substitute(v, s);
}
void Evaluator::store(const Poly& address, E v, E pred, Effect::Kind kind, StepOp op) {
  Effect e;
  e.base = split_address(address, e.addr);
  if (is_unknown(v)) throw Refusal(std::string("a stored value is not understood: ") + v->why);
  const auto unknown = [](E x) { return x->k == Kind::Unknown; };
  if (uses(e.addr, no_symbol, unknown)) throw Refusal("a store address is not understood");
  if (e.base == shared) {
    const Bounds b = range(e.addr);
    if (b.lo < 0 || b.hi + size_of(v) > launch.shared_bytes) throw Refusal("shared memory access that may be out of bounds");
  }
  e.kind = kind, e.op = op, e.ty = v->ty, e.val = v, e.pred = pred, e.phase = phase, e.seq = ++sequence;
  effects.push_back(std::move(e));
  drop_overwritten(effects, region_start);
}

// ---- instructions ---------------------------------------------------------------------------------------------------------------------------------

E Evaluator::call(CallInst* C, E pred) {
  const Function* f = C->getCalledFunction();
  if (!f) throw Refusal("indirect call");
  const ir::IntrInfo gw = ir::parse(f->getName());
  const auto number = [](uint64_t v, Ty ty) { return make_int(constant(int64_t(v)), ty); };
  switch (gw.id) {
    case ir::Intr::Tid: return make_int(tid[gw.axis], Ty::I32);
    case ir::Intr::Ctaid: return make_int(ctaid[gw.axis], Ty::I32);
    case ir::Intr::Ntid: return number(launch.block[gw.axis], Ty::I32);
    case ir::Intr::Nctaid: return number(launch.grid[gw.axis], Ty::I32);
    case ir::Intr::DynShared: return number(launch.dynamic_shared, type_of(C->getType()));
    case ir::Intr::GridId: return number(launch.grid_id, type_of(C->getType()));
    case ir::Intr::SharedSize: return number(launch.shared_bytes, type_of(C->getType()));
    case ir::Intr::Barrier: {
      const auto differs = [](int s) { return symbol_info(s).k == SymbolKind::Gid; };
      if (uses(pred, differs, [](E e) { return e->k == Kind::Load; })) throw Refusal("a barrier that not all threads may reach");
      phase++;
      return nullptr;
    }
    default: break;
  }
  if (const auto* i = dyn_cast<IntrinsicInst>(C); i && (i->isAssumeLikeIntrinsic() || i->isLifetimeStartOrEnd())) return nullptr;
  if (!C->getType()->isVoidTy()) {
    std::vector<E> a;
    for (const Use& u : C->args()) a.push_back(value(u.get()));
    if (const E r = pure_call(C, a)) return r;
  }
  throw Refusal("call to " + f->getName().str());
}
E Evaluator::address_of(GetElementPtrInst* g) {
  const E base = value(g->getPointerOperand());
  if (is_unknown(base)) return base;
  Poly p = poly_of(base);
  for (auto t = gep_type_begin(g), end = gep_type_end(g); t != end; ++t) {
    if (StructType* s = t.getStructTypeOrNull()) {
      const uint64_t field = cast<ConstantInt>(t.getOperand())->getZExtValue();
      p = p + constant(int64_t(layout.getStructLayout(s)->getElementOffset(unsigned(field))));
      continue;
    }
    const E index = value(t.getOperand());
    if (is_unknown(index)) return make_unknown(Ty::I64, index->why);
    Poly i;
    if (!as_signed(poly_of(index), bits_of(index->ty), i)) return make_unknown(Ty::I64, "an index that may wrap");
    p = p + i * int64_t(t.getSequentialElementStride(layout));
  }
  return make_int(p, Ty::I64);
}
// The value of an instruction, or null if it has none.
E Evaluator::compute(Instruction& I, E pred) {
  if (auto* b = dyn_cast<BinaryOperator>(&I)) return binary(b, value(b->getOperand(0)), value(b->getOperand(1)));
  if (auto* c = dyn_cast<CastInst>(&I)) return convert(c, value(c->getOperand(0)));
  if (auto* c = dyn_cast<ICmpInst>(&I)) return compare(c->getPredicate(), value(c->getOperand(0)), value(c->getOperand(1)));
  if (auto* c = dyn_cast<FCmpInst>(&I)) return make_fcmp(c->getPredicate(), value(c->getOperand(0)), value(c->getOperand(1)));
  if (auto* s = dyn_cast<SelectInst>(&I)) return make_select(value(s->getCondition()), value(s->getTrueValue()), value(s->getFalseValue()));
  if (I.getOpcode() == Instruction::FNeg) return make_op(Op::FNeg, type_of(I.getType()), {value(I.getOperand(0))});
  if (isa<FreezeInst>(I)) return value(I.getOperand(0));
  if (auto* g = dyn_cast<GetElementPtrInst>(&I)) return address_of(g);
  if (auto* c = dyn_cast<CallInst>(&I)) return call(c, pred);
  if (isa<FenceInst>(I)) return nullptr;

  if (auto* l = dyn_cast<LoadInst>(&I)) {
    if (!l->isSimple()) throw Refusal("volatile or atomic load");
    const Ty ty = type_of(l->getType());
    const E a = value(l->getPointerOperand());
    if (is_unknown(a)) return make_unknown(ty, a->why);
    const Poly p = poly_of(a);
    for (const auto& x : p.terms) {
      if (degree(x.first) != 1 || symbol_info(factor(x.first, 0)).k != SymbolKind::Block) continue;
      const Poly offset = p - symbol(factor(x.first, 0));
      if (!offset.is_constant()) return make_unknown(ty, "a parameter or module variable that is read by index");
      const int index = symbol_info(factor(x.first, 0)).axis;
      return slot_value(index < 0 ? Slot::Param : Slot::Const, index, offset.constant_term(), ty);
    }
    if (uses(p, no_symbol, [&](E e) { return e->k == Kind::Unknown || (trial && e->k == Kind::Placeholder); }))
      return make_unknown(ty, "load from an address that is not understood");
    return load(p, ty, effects, region_start);
  }
  if (auto* s = dyn_cast<StoreInst>(&I)) {
    if (!s->isSimple()) throw Refusal("volatile or atomic store");
    if (trial) return nullptr;
    const E a = value(s->getPointerOperand()), v = value(s->getValueOperand());
    if (is_unknown(a)) throw Refusal(std::string("a store address is not understood: ") + a->why);
    if (v->ty == Ty::I1) throw Refusal("a stored bit");
    store(poly_of(a), v, pred, Effect::Set, StepOp::IAdd);
    return nullptr;
  }
  if (auto* r = dyn_cast<AtomicRMWInst>(&I)) {
    if (!r->use_empty()) throw Refusal("an atomic operation whose result is used");
    if (trial) return nullptr;
    const StepOp op = atomic_step(r->getOperation());
    const E a = value(r->getPointerOperand());
    if (is_unknown(a)) throw Refusal(std::string("the address of an atomic operation is not understood: ") + a->why);
    store(poly_of(a), value(r->getValOperand()), pred, Effect::Atomic, op);
    return nullptr;
  }
  throw Refusal(std::string("instruction ") + I.getOpcodeName());
}
void Evaluator::step_over(Instruction& I, E pred) {
  if (isa<PHINode>(I) || I.isTerminator()) return;
  if (const E v = compute(I, pred)) env[&I] = v;
}

// ---- control flow ---------------------------------------------------------------------------------------------------------------------------------

// The blocks of one loop level (null: of the function) in reverse post order. Of an inner loop only the header is among them; it stands for the whole loop.
std::vector<BasicBlock*> Evaluator::blocks_of(Loop* L) {
  std::vector<BasicBlock*> r;
  for (BasicBlock* b : order) {
    Loop* l = loop_info.getLoopFor(b);
    if (l == L || (l && l->getHeader() == b && l->getParentLoop() == L)) r.push_back(b);
  }
  return r;
}
E Evaluator::entry_condition(BasicBlock* B, Loop* L, const std::vector<std::pair<BasicBlock*, E>>& in, const std::map<BasicBlock*, E>& reached) {
  if (in.size() == 1) return in[0].second;
  BasicBlock* D = dominators.getNode(B)->getIDom()->getBlock();
  if (Loop* l = loop_info.getLoopFor(D); l != L) {  // behind an inner loop
    while (l->getParentLoop() != L) l = l->getParentLoop();
    D = l->getHeader();
  }
  if (const auto it = reached.find(D); it != reached.end() && post_dominators.dominates(B, D)) return it->second;
  E any = make_false();
  for (const auto& edge : in) any = make_or(any, edge.second);
  return any;
}

bool no_rounds(const Poly& T) { return range(T).hi <= 0; }
bool always_zero(const Poly& p) {
  const Bounds b = range(p);
  return b.lo == 0 && b.hi == 0;
}
// Do a and b have the same value whenever c holds?
bool equal_under(E c, E a, E b) {
  if (a == b) return true;
  if (is_unknown(a) || is_unknown(b) || is_unknown(c) || a->ty != b->ty || a->ty == Ty::I1) return false;
  if (c->k == Kind::Or) return std::all_of(c->a.begin(), c->a.end(), [&](E x) { return equal_under(x, a, b); });
  const Assume assume(conditions_of(c));
  if (!is_float(a->ty) && always_zero(poly_of(a) - poly_of(b))) return true;
  const auto split = [](E e, std::vector<Step>& steps) {  // into start value and those steps that happen
    e = inner(as_integer(e));
    if (e->k != Kind::Fold) return e;
    steps = e->steps;
    while (!steps.empty() && steps.back().loop && no_rounds(steps.back().T)) steps.pop_back();
    return e->a[0];
  };
  std::vector<Step> p, q;
  if (split(a, p) != split(b, q) || p.size() != q.size()) return false;
  for (size_t i = 0; i < p.size(); i++) {
    if (p[i].loop && q[i].loop && always_zero(p[i].T - q[i].T)) q[i].T = p[i].T;
    if (!same_step(p[i], q[i])) return false;
  }
  return true;
}
// The value of a phi. `pred` is known to hold.
E Evaluator::joined(PHINode& phi, const std::vector<std::pair<BasicBlock*, E>>& in, E pred) {
  const std::vector<E> known = conditions_of(pred);
  std::vector<std::pair<E, E>> cases;  // condition beyond pred, value
  for (const auto& [from, condition] : in) {
    Value* v = phi.getIncomingValueForBlock(from);
    if (isa<UndefValue>(v)) continue;
    E extra = make_true();
    for (E c : conditions_of(condition))
      if (!contains(known, c)) extra = make_and(extra, c);
    cases.push_back({extra, value(v)});
  }
  if (cases.empty()) return value(UndefValue::get(phi.getType()));
  // One incoming value may already be right on all paths, such as a sum over k < n next to the constant 0 on the edge that is taken for n == 0.
  for (size_t i = 0; i < cases.size() && cases.size() > 1; i++) {
    bool covers = !is_unknown(cases[i].second);
    for (size_t j = 0; j < cases.size() && covers; j++) covers = i == j || equal_under(cases[j].first, cases[j].second, cases[i].second);
    if (covers) return cases[i].second;
  }
  E v = cases.back().second;
  for (size_t i = cases.size() - 1; i-- > 0;) v = make_select(cases[i].first, cases[i].second, v);
  return v;
}
// Evaluates the blocks of one loop level. Values that meet are joined with the conditions of the edges.
void Evaluator::region(Loop* L, Edges& edges) {
  std::map<BasicBlock*, E> reached;
  BasicBlock* header = L ? L->getHeader() : &F.getEntryBlock();
  for (BasicBlock* B : blocks_of(L)) {
    std::vector<std::pair<BasicBlock*, E>> in;
    if (B != header) {
      for (BasicBlock* p : predecessors(B))
        if (const auto it = edges.find({p, B}); it != edges.end() && it->second->k != Kind::False)
          if (std::none_of(in.begin(), in.end(), [p](const auto& x) { return x.first == p; })) in.push_back({p, it->second});
      if (in.empty()) continue;  // not reached in this launch
    }
    E pred = B == header ? make_true() : entry_condition(B, L, in, reached);
    if (is_unknown(pred)) {
      if (!trial) throw Refusal(std::string("control flow is not understood: ") + pred->why);
      pred = make_fcmp(1000 + ++ctx->unique, make_placeholder(Ty::F32), make_placeholder(Ty::F32));  // some condition
    }
    reached[B] = pred;
    const Assume assume(conditions_of(pred));
    if (Loop* inner_loop = loop_info.getLoopFor(B); inner_loop != L) {
      loop(inner_loop, pred, edges);
      continue;
    }
    if (B != header) {
      std::vector<std::pair<PHINode*, E>> now;  // phis take their values at the same time
      for (PHINode& phi : B->phis())
        if (!exit_values.count(&phi)) now.push_back({&phi, joined(phi, in, pred)});
      for (const auto& [phi, v] : now) env[phi] = v;
    }
    for (Instruction& I : *B) step_over(I, pred);

    const Instruction* end = B->getTerminator();
    if (isa<ReturnInst>(end) || isa<UnreachableInst>(end)) continue;
    const auto* br = dyn_cast<BranchInst>(end);
    if (!br) throw Refusal("a branch with many targets");
    BasicBlock *yes = br->getSuccessor(0), *no = br->getSuccessor(br->getNumSuccessors() - 1);
    if (yes == no) edges[{B, yes}] = pred;
    else if (L && L->isLoopExiting(B)) edges[{B, L->contains(yes) ? yes : no}] = pred;  // the counter takes care of the other one
    else {
      const E c = value(br->getCondition());
      edges[{B, yes}] = make_and(pred, c);
      edges[{B, no}] = make_and(pred, make_not(c));
    }
  }
}

// ---- loops ----------------------------------------------------------------------------------------------------------------------------------------

void Evaluator::start_round(Carried& c) {
  c.ph = make_placeholder(type_of(c.phi->getType()));
  env[c.phi] = as_integer(c.ph);
}
// Which variables grow by the same amount in every round? Uses the values of the trial.
void Evaluator::find_linear(std::vector<Carried>& carried, BasicBlock* latch, int t) {
  const auto varies = [t](int s) { return s == t || (symbol_info(s).k == SymbolKind::Counter && symbol_info(s).hi >= kInfinite); };
  const auto unusable = [](E e) { return e->k == Kind::Placeholder || e->k == Kind::Unknown || e->k == Kind::Load; };
  for (Carried& c : carried) {
    Value* next = c.phi->getIncomingValueForBlock(latch);
    if (is_float(c.ph->ty) || is_unknown(c.init) || (!env.count(next) && !isa<Constant>(next))) continue;
    const E step = value(next);
    if (is_unknown(step)) continue;
    const Poly increment = poly_of(step) - poly_of(c.ph);
    if (uses(increment, varies, unusable)) continue;
    c.linear = true;
    c.increment = increment;
    env[c.phi] = make_int(poly_of(c.init) + symbol(t) * increment, c.ph->ty);
  }
}
// The number of rounds after which the exit test says stop, with t as the number of the round. The range of t is assumed first and checked afterwards.
Poly Evaluator::rounds_until_exit(Loop* L, int t) {
  BasicBlock* exiting = L->getExitingBlock();
  const auto* br = dyn_cast<BranchInst>(exiting->getTerminator());
  const auto* test = br && br->isConditional() ? dyn_cast<ICmpInst>(br->getCondition()) : nullptr;
  if (!test) throw Refusal("the exit test of a loop is no integer comparison");
  const int go_on = L->contains(br->getSuccessor(0)) ? test->getPredicate() : test->getInversePredicate();
  const std::function<void(Value*)> evaluate_operand = [&](Value* v) {
    auto* I = dyn_cast<Instruction>(v);
    if (!I || !L->contains(I) || (isa<PHINode>(I) && I->getParent() == L->getHeader())) return;
    if (isa<PHINode>(I) || loop_info.getLoopFor(I->getParent()) != L) throw Refusal("the exit test of a loop depends on control flow inside it");
    for (const Use& u : I->operands()) evaluate_operand(u.get());
    if (!isa<CallInst>(I) || cast<CallInst>(I)->doesNotAccessMemory()) step_over(*I, make_true());
  };
  const auto before = env;
  const bool was_trial = trial;
  trial = true;
  std::string why;
  for (const Int128 bound : {kInfinite, Int128(1) << 30, Int128(1) << 26, Int128(1) << 20, Int128(1) << 14}) {
    ctx->symbols[size_t(t)].hi = bound;
    try {
      evaluate_operand(test->getOperand(0));
      evaluate_operand(test->getOperand(1));
      const Poly T = first_failure(go_on, value(test->getOperand(0)), value(test->getOperand(1)), t);
      env = before, trial = was_trial;
      if (bound < kInfinite && range(T).hi > bound) throw Refusal("a loop that is too long");
      return T;
    } catch (const Refusal& r) { why = r.what(); }
    env = before;
  }
  trial = was_trial;
  throw Refusal(why);
}
void Evaluator::read_accumulations(std::vector<Carried>& carried, BasicBlock* latch) {
  for (Carried& c : carried) {
    if (c.linear) continue;
    c.step = value(c.phi->getIncomingValueForBlock(latch));
    c.fold = !is_unknown(c.step) && !is_unknown(c.init) && as_accumulation(c.step, c.ph, c.steps);
    for (const Step& n : c.steps)
      for (const Carried& other : carried)
        if (!other.linear && uses(n, other.ph)) c.fold = false;
  }
}

// Do the store a and an access to `address` in any two rounds of the loops inside the current one touch different cells?
bool Evaluator::disjoint_rounds(const Effect& a, const Poly& address, int bytes) {
  Substitution other_round;
  uses(address, [&](int s) {
    if (symbol_info(s).k == SymbolKind::Counter && std::find(open.begin(), open.end(), s) == open.end() && !other_round.symbols.count(s))
      other_round.symbols[s] = symbol(new_symbol(SymbolKind::Counter, "t'", 0, symbol_info(s).hi));
    return false;
  }, no_expr);
  return disjoint(a.addr, size_of(a.val), other_round.symbols.empty() ? address : substitute(address, other_round), bytes);
}
// A load that is left in the body stands for memory before the loop. So no round may have written the cell before; the exception is a store that reads its own
// cell, which close_effect() deals with.
void Evaluator::check_loads(Loop* L, const std::vector<Carried>& carried, const std::vector<Effect>& body) {
  const auto check = [&](const std::vector<E>& loads, size_t own) {
    for (E l : loads) {
      Poly address;
      const int base = split_address(l->p, address);
      for (size_t j = 0; j < body.size(); j++)
        if (body[j].base == base && j != own && !disjoint_rounds(body[j], address, size_of(l))) throw Refusal("a loop reads cells that it writes");
    }
  };
  const size_t none = body.size();
  for (const Carried& c : carried)
    if (!c.linear && !is_unknown(c.step)) check(loads_in(c.step), none);
  for (PHINode& phi : L->getExitBlock()->phis()) check(loads_in(value(phi.getIncomingValueForBlock(L->getExitingBlock()))), none);
  for (size_t i = 0; i < body.size(); i++) {
    check(loads_in(body[i].val), body[i].kind == Effect::Set ? i : none);
    check(loads_in(body[i].pred), none);
    check(loads_in(body[i].addr), none);
  }
}

static E repeated(const std::vector<Step>& steps, E init, int t, const Poly& rounds) {
  if (steps.empty()) return init;
  Step loop;
  loop.loop = true, loop.counter = new_counter(rounds), loop.T = rounds;
  loop.body = replace(steps, t, symbol(loop.counter));
  return as_integer(make_fold(init, {loop}));
}
// The value of a carried variable after so many rounds.
E Evaluator::after_rounds(const std::vector<Carried>& all, size_t which, int t, const Poly& rounds) {
  const Carried& c = all[which];
  if (c.fold) return repeated(c.steps, c.init, t, rounds);
  std::vector<size_t> states{which};  // and every variable that it depends on
  for (size_t i = 0; i < states.size(); i++)
    for (size_t j = 0; j < all.size(); j++)
      if (!all[j].linear && std::find(states.begin(), states.end(), j) == states.end() && uses(all[states[i]].step, all[j].ph)) states.push_back(j);
  if (states.size() > 8) return make_unknown(c.ph->ty, "a loop with too many variables that depend on each other");
  std::sort(states.begin(), states.end());
  auto it = std::find_if(recurrences.begin(), recurrences.end(), [&](const Recurrence& r) { return r.t == t && r.rounds == rounds && r.states == states; });
  if (it == recurrences.end()) it = recurrences.insert(it, {t, rounds, states, new_counter(rounds)});
  const int k = it->counter;
  std::vector<E> init, step, ph;
  for (size_t i : states) {
    if (is_unknown(all[i].init) || is_unknown(all[i].step)) return make_unknown(c.ph->ty, "a loop-carried value is not understood");
    init.push_back(all[i].init);
    step.push_back(replace(all[i].step, t, symbol(k)));
    ph.push_back(all[i].ph);
  }
  const auto position = std::find(states.begin(), states.end(), which) - states.begin();
  return as_integer(make_recurrence(int(position), init, step, ph, k, rounds));
}
// What v, computed in the body, is in the given round.
E Evaluator::at_round(E v, const std::vector<Carried>& all, int t, const Poly& round) {
  if (is_unknown(v)) return v;
  Substitution s;
  s.symbols[t] = round;
  for (size_t i = 0; i < all.size(); i++) {
    const Carried& c = all[i];
    if (c.linear || !(v == c.step || uses(v, c.ph))) continue;
    const E end = after_rounds(all, i, t, round + constant(1)), start = after_rounds(all, i, t, round);
    if (is_unknown(end) || is_unknown(start)) return is_unknown(end) ? end : start;
    s.values[c.step] = s.values[inner(c.step)] = end;
    s.values[c.ph] = start;
  }
  return substitute(v, s);
}
// Turns a store of one round into the store of the whole loop.
void Evaluator::close_effect(Effect& e, const std::vector<Effect>& body, size_t index, const std::vector<Carried>& all, int t, const Poly& rounds) {
  const auto placeholder = [](E x) { return x->k == Kind::Placeholder; };
  if (uses(e.addr, no_symbol, placeholder)) throw Refusal("a store address depends on data that a loop computes");
  if (e.kind == Effect::Atomic) {
    e.val = at_round(e.val, all, t, symbol(t));
    e.loops.insert(e.loops.begin(), {t, rounds});
    return;
  }
  for (size_t j = 0; j < body.size(); j++)
    if (j != index && body[j].base == e.base && !disjoint_rounds(e, body[j].addr, size_of(body[j].val))) throw Refusal("a loop stores to a cell twice");
  E own = nullptr;  // the store reads its own cell
  for (E l : loads_in(e.val)) {
    Poly address;
    if (split_address(l->p, address) != e.base) continue;
    if (!(address == e.addr) || size_of(l) != size_of(e.val)) throw Refusal("a loop reads cells that it writes elsewhere");
    own = l;
  }
  const bool moves = uses(e.addr, t);
  if (moves) {  // every round has cells of its own
    e.loops.insert(e.loops.begin(), {t, rounds});
    if (!injective(e.addr, size_of(e.val), e.loops)) throw Refusal("a loop may store to a cell twice");
    e.val = at_round(e.val, all, t, symbol(t));
    return;
  }
  if (!e.loops.empty() && !injective(e.addr, size_of(e.val), e.loops)) throw Refusal("a loop may store to a cell twice");
  const bool conditional = uses(e.pred, [t](int s) { return s == t; }, placeholder);
  if (own) {  // the cell is an accumulator
    const E ph = make_placeholder(own->ty);
    Substitution s;
    s.values[own] = as_integer(ph);
    std::vector<Step> steps;
    if (!as_accumulation(substitute(e.val, s), ph, steps)) throw Refusal("a loop updates a cell in a way that is no accumulation");
    for (Step& n : steps) {
      for (const Carried& c : all)
        if (!c.linear && uses(n, c.ph)) throw Refusal("a loop accumulates in a cell what it computes in variables");
      if (conditional) guard_step(n, e.pred);
    }
    if (conditional) e.pred = make_true();
    e.val = repeated(steps, as_integer(own), t, rounds);
  } else {
    if (conditional) throw Refusal("a loop overwrites a cell conditionally");
    if (!prove(rounds - constant(1))) throw Refusal("a loop that may not run writes a cell");
    e.val = at_round(e.val, all, t, rounds - constant(1));
  }
  for (Dim& d : e.loops) d.T = replace(d.T, t, rounds - constant(1));
}

void Evaluator::loop(Loop* L, E pred, Edges& edges) {
  BasicBlock *header = L->getHeader(), *latch = L->getLoopLatch(), *before = L->getLoopPreheader(), *exiting = L->getExitingBlock(), *exit = L->getExitBlock();
  if (!latch || !before || !exiting || !exit) throw Refusal("a loop with several exits");
  const bool at_end = exiting == latch;  // the exit test comes last, so the body runs at least once
  if (!at_end && exiting != header) throw Refusal("a loop with its exit in the middle");
  if (!at_end && std::any_of(header->begin(), header->end(), [](const Instruction& I) { return I.mayWriteToMemory(); }))
    throw Refusal("a loop with an effect in front of its exit test");  // it happens once more than the rest of the body
  std::vector<Carried> carried;
  for (PHINode& phi : header->phis()) {
    if (phi.getType()->isIntegerTy(1)) throw Refusal("a loop-carried bit");
    Carried c;
    c.phi = &phi;
    c.init = value(phi.getIncomingValueForBlock(before));
    carried.push_back(std::move(c));
  }

  // The trial. It may fail half way; what it found is enough if it covers the exit test.
  const std::vector<Effect> outer_effects = effects;
  const int outer_phase = phase;
  const size_t outer_start = region_start, conditions = ctx->path.size();
  const bool outer_trial = trial;
  for (Carried& c : carried) start_round(c);
  std::string trouble;
  region_start = effects.size();
  trial = true;
  const size_t outer_open = open.size();
  try {
    Edges inside;
    region(L, inside);
  } catch (const Refusal& r) {
    trouble = r.what();
    ctx->path.resize(conditions);
    open.resize(outer_open);
  }
  trial = outer_trial;
  effects = outer_effects;
  phase = outer_phase;

  // The number of rounds.
  const int t = new_symbol(SymbolKind::Counter, "", 0, kInfinite);
  ctx->symbols[size_t(t)].name = "t" + std::to_string(t);
  find_linear(carried, latch, t);
  Poly T;
  try {
    T = rounds_until_exit(L, t);
  } catch (const Refusal& r) { throw trouble.empty() ? r : Refusal(std::string(r.what()) + " (" + trouble + ")"); }
  const Poly rounds = at_end ? T + constant(1) : T;
  const Bounds most = range(rounds);
  const auto count_to = [&](const Poly& n, Int128 last) { ctx->symbols[size_t(t)].T = n, ctx->symbols[size_t(t)].hi = std::max<Int128>(0, last); };
  for (Carried& c : carried)
    if (!c.linear) start_round(c);

  if (!at_end && rounds.is_zero()) {  // only the exit test runs, once
    Substitution s;
    s.symbols[t] = Poly();
    for (const Carried& c : carried)
      if (!c.linear) s.values[c.ph] = c.init;
    region_start = outer_start;
    for (Instruction& I : *header) step_over(I, make_true());
    for (PHINode& phi : exit->phis()) {
      const E v = value(phi.getIncomingValueForBlock(exiting));
      env[&phi] = is_unknown(v) ? v : look_up_again(substitute(v, s), effects, region_start);
      exit_values.insert(&phi);
    }
    edges[{exiting, exit}] = pred;
    return;
  }

  // If the exit test comes first, the header runs once more than the rest. What leaves the loop is computed there, for 0 <= t <= rounds.
  std::vector<std::pair<PHINode*, E>> leaving;
  if (!at_end) {
    count_to(rounds + constant(1), most.hi >= kInfinite ? kInfinite : most.hi);
    region_start = effects.size();
    for (Instruction& I : *header) step_over(I, make_true());
    for (PHINode& phi : exit->phis()) leaving.push_back({&phi, value(phi.getIncomingValueForBlock(exiting))});
  }

  // The body, for 0 <= t < rounds.
  count_to(rounds, most.hi >= kInfinite ? kInfinite : most.hi - 1);
  region_start = effects.size();
  open.push_back(t);
  {
    Edges inside;
    region(L, inside);
  }
  open.pop_back();
  const std::vector<Effect> body(effects.begin() + long(region_start), effects.end());
  effects.resize(region_start);
  region_start = outer_start;
  read_accumulations(carried, latch);
  if (at_end)
    for (PHINode& phi : exit->phis()) leaving.push_back({&phi, value(phi.getIncomingValueForBlock(exiting))});
  if (!trial && !body.empty()) check_loads(L, carried, body);

  for (const auto& [phi, v] : leaving) {
    env[phi] = look_up_again(at_round(v, carried, t, T), effects, region_start);
    exit_values.insert(phi);
  }
  edges[{exiting, exit}] = pred;
  if (trial) return;
  std::vector<Effect> closed = body;
  for (size_t i = 0; i < closed.size(); i++) {
    close_effect(closed[i], body, i, carried, t, rounds);
    if (is_unknown(closed[i].val)) throw Refusal(closed[i].val->why);
  }
  reroll_effects(closed, t);
  for (Effect& e : closed) {
    e.val = look_up_again(e.val, effects, region_start);
    if (is_unknown(e.val)) throw Refusal(e.val->why);
    e.pred = make_and(pred, e.pred);
    effects.push_back(std::move(e));
    join_tail(effects, region_start);
    drop_overwritten(effects, region_start);
  }
}

void Evaluator::run() {
  if (info.uses_warp_ops) throw Refusal("the kernel exchanges values inside warps");
  if (info.may_spin) throw Refusal("the kernel waits for other threads");
  if (info.host_visible_effects) throw Refusal("the kernel prints or allocates");
  params = new_symbol(SymbolKind::Block, "params", kLowestAddress, kHighestAddress - 1);
  ctx->symbols[size_t(params)].axis = -1;
  shared = new_symbol(SymbolKind::Shared, "shared", kLowestAddress, kHighestAddress - 1);
  for (int a = 0; a < 3; a++) {
    const int64_t block = launch.block[a];
    out.extent[a] = int64_t(launch.grid[a]) * block;
    if (out.extent[a] > INT32_MAX) throw Refusal("the launch is too large");
    out.gid[a] = new_symbol(SymbolKind::Gid, std::string("g") + "xyz"[a], 0, out.extent[a] - 1);
    ctx->symbols[size_t(out.gid[a])].axis = a;
    ctx->symbols[size_t(out.gid[a])].T = constant(out.extent[a]);
    ctaid[a] = floor_div(symbol(out.gid[a]), block);
    tid[a] = symbol(out.gid[a]) - ctaid[a] * block;
  }
  Edges edges;
  region(nullptr, edges);
  std::erase_if(effects, [this](const Effect& e) { return e.base == shared; });  // dies with the block
  const auto is_shared = [this](int s) { return s == shared; };
  const auto unresolved = [](E e) { return e->k == Kind::Unknown || e->k == Kind::Placeholder; };
  for (const Effect& e : effects)
    if (uses(e.val, is_shared, unresolved) || uses(e.pred, is_shared, unresolved) || uses(e.addr, is_shared, unresolved))
      throw Refusal("a result depends on shared memory that was never written");
  out.effects = std::move(effects);
}

}  // namespace

Summary evaluate(Function& kernel, const KernelInfo& info, const GwLaunch& launch, const uint64_t* slots) {
  Summary r;
  r.ctx = std::make_unique<Context>();
  const Activate activate(r.ctx.get());
  new_symbol(SymbolKind::Free, "none");
  try {
    Evaluator(kernel, info, launch, slots, r).run();
    r.ok = true;
  } catch (const Refusal& e) { r.why = e.what(); }
  return r;
}
std::string to_string(const Summary& s) {
  const Activate activate(s.ctx.get());
  std::string r = s.ok ? "" : "not understood: " + s.why + "\n";
  for (const Effect& e : s.effects) {
    r += e.kind == Effect::Set ? "set " : std::string("atomic ") + step_name(e.op) + " ";
    r += symbol_info(e.base).name + "[" + to_string(e.addr) + "]";
    for (const Dim& d : e.loops) r += " for " + symbol_info(d.counter).name + "<" + to_string(d.T);
    if (e.pred->k != Kind::True) r += " if " + to_string(e.pred);
    r += "\n    = " + to_string(e.val) + "\n";
  }
  return r;
}

}  // namespace gw::lift
