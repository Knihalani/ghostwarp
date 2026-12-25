// LLVM values as Expr trees, by way of ScalarEvolution.
#include "analysis/symbolic.h"

#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/Analysis/ScalarEvolutionExpressions.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Operator.h>

#include <algorithm>

#include "base/kernel_ir.h"

namespace gw::analysis {
using namespace llvm;
namespace {

constexpr int kMaxDepth = 100;       // of recursion
constexpr size_t kMaxNodes = 256;    // of a tree; larger ones are of no use to anybody
constexpr size_t kMaxAlternatives = 8;

size_t count_nodes(const Expr& e) {
  size_t n = 1;
  for (const Expr& x : e.s) n += count_nodes(x);
  return n;
}
bool contains_symbol(const Expr& e, int64_t index) {
  return any_of(e, [index](const Expr& x) { return x.kind == Expr::Sym && x.c == index; });
}
const PHINode* header_phi(const Value* v, const LoopInfo& loops) {
  const auto* p = dyn_cast<PHINode>(v);
  const Loop* l = p ? loops.getLoopFor(p->getParent()) : nullptr;
  return l && l->getHeader() == p->getParent() ? p : nullptr;
}

}  // namespace

int slot_of(const Value* v, const Function& f, const KernelInfo& info) {
  const auto* load = dyn_cast<LoadInst>(v);
  if (!load) return -1;
  const DataLayout& dl = f.getParent()->getDataLayout();
  APInt offset(64, 0);
  const Value* base = load->getPointerOperand()->stripAndAccumulateConstantOffsets(dl, offset, true);
  const bool param = base == f.getArg(0);
  const auto* global = dyn_cast<GlobalVariable>(base);
  if ((!param && !global) || (global && !load->hasMetadata(LLVMContext::MD_invariant_load))) return -1;
  const uint64_t at = offset.getZExtValue(), size = dl.getTypeStoreSize(load->getType()).getFixedValue();
  for (size_t i = 0; i < info.slots.size(); i++) {
    const Slot& s = info.slots[i];
    if (s.size != size || s.offset != at || (s.source == Slot::Param) != param) continue;
    if (global && (s.index >= info.globals.size() || info.globals[s.index] != global->getName())) continue;
    return int(i);
  }
  return -1;
}

Symbolic::Symbolic(Function& f, const KernelInfo& info, Analyses& a) : f_(f), info_(info), a_(a), build_(int(info.slots.size())) {
  int64_t id = 0;
  for (const Loop* l : a.loops.getLoopsInPreorder()) loop_ids_[l] = ++id;
}

// Bounds of loops depend on where they are looked at: a block behind the exit test of a loop runs once less than the header.
void Symbolic::enter(const BasicBlock* at) {
  if (at == at_) return;
  at_ = at;
  memo_.clear();
}

Expr Symbolic::opaque(const Value* v) {
  int index;
  const auto it = v ? opaque_index_.find(v) : opaque_index_.end();
  if (it != opaque_index_.end()) index = it->second;
  else {
    index = int(opaque_.size());
    opaque_.push_back(v);
    if (v) opaque_index_[v] = index;
  }
  return Expr::symbol(build_.opaque_base() + index);
}

Expr Symbolic::seal(const Expr& e) const {
  static const Expr unknown;
  return build_.replace(e, [this](const Expr& x) { return x.kind == Expr::Sym && x.c >= build_.opaque_base() ? &unknown : nullptr; });
}

Expr Symbolic::extended(const SCEV* s, bool is_signed) {
  const uint64_t bits = a_.scev.getTypeSizeInBits(s->getType());
  if (bits > 64) return opaque(nullptr);
  return build_.cast(is_signed ? Expr::SExt : Expr::ZExt, uint8_t(bits), translate(s));
}

// The result is congruent to s modulo 2^(width of s).
Expr Symbolic::translate(const SCEV* s) {
  if (const auto it = memo_.find(s); it != memo_.end()) return it->second;
  if (depth_ >= kMaxDepth || isa<SCEVCouldNotCompute>(s) || a_.scev.getTypeSizeInBits(s->getType()) > 64) return opaque(nullptr);
  depth_++;
  const auto operands = [this](const SCEVNAryExpr* n) {
    std::vector<Expr> r;
    for (const SCEV* x : n->operands()) r.push_back(translate(x));
    return r;
  };
  const auto extended_operands = [this](const SCEVNAryExpr* n, bool is_signed) {
    std::vector<Expr> r;
    for (const SCEV* x : n->operands()) r.push_back(extended(x, is_signed));
    return r;
  };
  Expr e;
  switch (s->getSCEVType()) {
    case scConstant: e = Expr::constant(cast<SCEVConstant>(s)->getAPInt().getSExtValue()); break;
    case scTruncate: e = translate(cast<SCEVCastExpr>(s)->getOperand()); break;
    case scPtrToInt: e = translate(cast<SCEVCastExpr>(s)->getOperand()); break;
    case scZeroExtend: e = extended(cast<SCEVCastExpr>(s)->getOperand(), false); break;
    case scSignExtend: e = extended(cast<SCEVCastExpr>(s)->getOperand(), true); break;
    case scAddExpr: e = build_.add(operands(cast<SCEVNAryExpr>(s))); break;
    case scMulExpr: e = build_.mul(operands(cast<SCEVNAryExpr>(s))); break;
    case scSMaxExpr: e = build_.min_max(Expr::SMax, extended_operands(cast<SCEVNAryExpr>(s), true)); break;
    case scSMinExpr: e = build_.min_max(Expr::SMin, extended_operands(cast<SCEVNAryExpr>(s), true)); break;
    case scUMaxExpr: e = build_.min_max(Expr::UMax, extended_operands(cast<SCEVNAryExpr>(s), false)); break;
    case scUMinExpr:
    case scSequentialUMinExpr: e = build_.min_max(Expr::UMin, extended_operands(cast<SCEVNAryExpr>(s), false)); break;
    case scUDivExpr: e = build_.div(Expr::UDiv, extended(cast<SCEVUDivExpr>(s)->getLHS(), false), extended(cast<SCEVUDivExpr>(s)->getRHS(), false)); break;
    case scAddRecExpr: {
      const auto* r = cast<SCEVAddRecExpr>(s);
      if (!r->isAffine() || !r->getLoop()->contains(at_)) { e = opaque(nullptr); break; }
      e = build_.loop(loop_ids_[r->getLoop()], translate(r->getStart()), translate(r->getStepRecurrence(a_.scev)), last_iteration(r->getLoop()));
      break;
    }
    case scUnknown: e = translate_value(cast<SCEVUnknown>(s)->getValue()); break;
    default: e = opaque(nullptr); break;
  }
  depth_--;
  if (count_nodes(e) > kMaxNodes) e = opaque(nullptr);
  memo_[s] = e;
  return e;
}

Expr Symbolic::translate_value(const Value* v) {
  if (const auto* c = dyn_cast<ConstantInt>(v)) return Expr::constant(c->getSExtValue());
  if (isa<ConstantPointerNull>(v)) return Expr::constant(0);
  if (isa<UndefValue>(v)) return opaque(nullptr);
  if (const int slot = slot_of(v, f_, info_); slot >= 0) {
    const uint8_t bits = uint8_t(8 * info_.slots[size_t(slot)].size);
    return build_.cast(Expr::SExt, bits, build_.sym(slot, bits));  // most integers are small and signed: the best guess at a representative
  }
  if (const auto* i = dyn_cast<Instruction>(v)) return translate_instruction(*i);
  return opaque(v);
}

Expr Symbolic::thread_in_block() const {
  const auto& b = build_;
  return b.add({b.launch(kTid), b.mul(b.launch(kNtid), b.launch(kTid + 1)), b.mul({b.launch(kNtid), b.launch(kNtid + 1), b.launch(kTid + 2)})});
}

Expr Symbolic::translate_instruction(const Instruction& i) {
  ScalarEvolution& se = a_.scev;
  const auto operand = [&](unsigned n) { return se.getSCEVAtScope(se.getSCEV(i.getOperand(n)), a_.loops.getLoopFor(at_)); };
  const Expr k32 = Expr::constant(32);
  switch (i.getOpcode()) {
    case Instruction::IntToPtr:
    case Instruction::PtrToInt:
    case Instruction::BitCast:
    case Instruction::Freeze:
      return se.isSCEVable(i.getOperand(0)->getType()) ? translate(operand(0)) : opaque(&i);
    case Instruction::SDiv: return build_.div(Expr::SDiv, extended(operand(0), true), extended(operand(1), true));
    case Instruction::SRem: {
      const Expr x = extended(operand(0), true), d = extended(operand(1), true);
      return build_.sub(x, build_.mul(d, build_.div(Expr::SDiv, x, d)));
    }
    case Instruction::AShr: {  // rounds down, while SDiv rounds towards zero: treat the two signs apart
      const auto* c = dyn_cast<ConstantInt>(i.getOperand(1));
      if (!c || c->getZExtValue() > 62) return opaque(&i);
      const Expr x = extended(operand(0), true), zero = Expr::constant(0), d = Expr::constant(int64_t(1) << c->getZExtValue());
      const Expr up = build_.div(Expr::SDiv, build_.min_max(Expr::SMax, {x, zero}), d);
      const Expr below = build_.add(build_.min_max(Expr::SMin, {x, zero}), Expr::constant(1 - d.c));
      return build_.add(up, build_.div(Expr::SDiv, below, d));
    }
    case Instruction::Call: {
      const Function* callee = cast<CallInst>(i).getCalledFunction();
      if (!callee) return opaque(&i);
      const ir::IntrInfo in = ir::parse(std::string_view(callee->getName()));
      switch (in.id) {
        case ir::Intr::Tid: return build_.launch(kTid + in.axis);
        case ir::Intr::Ntid: return build_.launch(kNtid + in.axis);
        case ir::Intr::Ctaid: return build_.launch(kCtaid + in.axis);
        case ir::Intr::Nctaid: return build_.launch(kNctaid + in.axis);
        case ir::Intr::DynShared: return build_.launch(kDynShared);
        case ir::Intr::WarpId: return build_.div(Expr::UDiv, thread_in_block(), k32);
        case ir::Intr::LaneId: {
          const Expr t = thread_in_block();
          return build_.sub(t, build_.mul(k32, build_.div(Expr::UDiv, t, k32)));
        }
        case ir::Intr::NWarpId: {
          const Expr n = build_.mul({build_.launch(kNtid), build_.launch(kNtid + 1), build_.launch(kNtid + 2)});
          return build_.div(Expr::UDiv, build_.add(n, Expr::constant(31)), k32);
        }
        default: return opaque(&i);
      }
    }
    default: return opaque(&i);
  }
}

Expr Symbolic::value(const Value* v, const BasicBlock* at, bool is_signed) {
  if (!a_.scev.isSCEVable(v->getType())) return {};
  enter(at);
  return seal(extended(a_.scev.getSCEVAtScope(a_.scev.getSCEV(const_cast<Value*>(v)), a_.loops.getLoopFor(at)), is_signed));
}

// ---- loops ----------------------------------------------------------------------------------------------------------------------------------

// The last iteration (from 0) in which at_ may run. Negative: at_ does not run in this loop at all.
Expr Symbolic::last_iteration(const Loop* loop) {
  SmallVector<BasicBlock*, 4> exiting;
  loop->getExitingBlocks(exiting);
  std::vector<Expr> bounds;
  for (BasicBlock* e : exiting) {
    const SCEV* n = a_.scev.getExitCount(loop, e, ScalarEvolution::Exact);
    if (isa<SCEVCouldNotCompute>(n)) n = a_.scev.getExitCount(loop, e, ScalarEvolution::SymbolicMaximum);
    if (isa<SCEVCouldNotCompute>(n)) continue;
    const bool tested_before = e != at_ && a_.dom.dominates(e, at_);  // the iteration that leaves the loop does not reach at_
    bounds.push_back(build_.add(extended(n, false), Expr::constant(tested_before ? -1 : 0)));
  }
  if (bounds.empty()) return opaque(nullptr);
  return build_.min_max(Expr::SMin, std::move(bounds));
}

Expr Symbolic::backedges(const Loop* loop, bool* exact) {
  enter(loop->getHeader());
  const SCEV* n = a_.scev.getBackedgeTakenCount(loop);
  *exact = !isa<SCEVCouldNotCompute>(n);
  if (!*exact) n = a_.scev.getSymbolicMaxBackedgeTakenCount(loop);
  return isa<SCEVCouldNotCompute>(n) ? Expr{} : seal(extended(n, false));
}

// ---- conditions -----------------------------------------------------------------------------------------------------------------------------

Expr Symbolic::comparison(const Value* a, const Value* b, CmpInst::Predicate p) {
  ScalarEvolution& se = a_.scev;
  if (!se.isSCEVable(a->getType()) || se.getTypeSizeInBits(a->getType()) > 64) return {};
  const Loop* scope = a_.loops.getLoopFor(at_);
  const bool is_signed = !ICmpInst::isUnsigned(p);
  Expr x = extended(se.getSCEVAtScope(se.getSCEV(const_cast<Value*>(a)), scope), is_signed);
  Expr y = extended(se.getSCEVAtScope(se.getSCEV(const_cast<Value*>(b)), scope), is_signed);
  const Expr minus_one = Expr::constant(-1);
  if (p == CmpInst::ICMP_EQ) return build_.both(build_.sub(x, y), build_.sub(y, x));
  if (p == CmpInst::ICMP_NE) return build_.either(build_.add(build_.sub(x, y), minus_one), build_.add(build_.sub(y, x), minus_one));
  if (p == CmpInst::ICMP_UGT || p == CmpInst::ICMP_UGE || p == CmpInst::ICMP_SGT || p == CmpInst::ICMP_SGE) {
    std::swap(x, y);
    p = CmpInst::getSwappedPredicate(p);
  }
  const bool strict = p == CmpInst::ICMP_ULT || p == CmpInst::ICMP_SLT;
  Expr r = build_.add(build_.sub(y, x), Expr::constant(strict ? -1 : 0));
  // Unsigned numbers from 2^63 up are negative here, and larger than all others: x < y if only y is negative, not if only x is, else as usual. Where the signs are known,
  // which is the normal case, only the difference is left.
  if (!is_signed && se.getTypeSizeInBits(a->getType()) == 64) {
    const Expr y_huge = build_.sub(minus_one, y);
    r = build_.either(build_.both(x, y_huge), build_.both(std::move(r), build_.either(x, y_huge)));
  }
  return r;
}

Expr Symbolic::condition(const Value* v, bool want) {
  if (depth_ >= kMaxDepth) return {};
  if (const auto* c = dyn_cast<ConstantInt>(v)) return c->isOne() == want ? ExprBuilder::always() : ExprBuilder::never();
  const auto* i = dyn_cast<Instruction>(v);
  if (!i) return {};
  const auto part = [&](const Value* x, bool w) {
    depth_++;
    Expr e = condition(x, w);
    depth_--;
    return e;
  };
  if (const auto* c = dyn_cast<ICmpInst>(i)) return comparison(c->getOperand(0), c->getOperand(1), want ? c->getPredicate() : c->getInversePredicate());
  if (isa<FreezeInst>(i)) return part(i->getOperand(0), want);
  if (const auto* s = dyn_cast<SelectInst>(i)) {
    return build_.either(build_.both(part(s->getCondition(), true), part(s->getTrueValue(), want)),
                         build_.both(part(s->getCondition(), false), part(s->getFalseValue(), want)));
  }
  switch (i->getOpcode()) {
    case Instruction::And:
    case Instruction::Or: {
      Expr x = part(i->getOperand(0), want), y = part(i->getOperand(1), want);
      return (i->getOpcode() == Instruction::And) == want ? build_.both(std::move(x), std::move(y)) : build_.either(std::move(x), std::move(y));
    }
    case Instruction::Xor:
      if (const auto* c = dyn_cast<ConstantInt>(i->getOperand(1))) return part(i->getOperand(0), c->isOne() != want);
      return {};
    default: return {};
  }
}

// Walks up the dominator tree. At every step from a block to its immediate dominator, the block runs whenever the dominator does, or whenever the dominator
// takes a certain branch, or nothing is known about when it runs.
Expr Symbolic::guard(const BasicBlock* at) {
  enter(at);
  Expr all = ExprBuilder::always();
  bool maybe = false;
  for (const Loop* l = a_.loops.getLoopFor(at); l; l = l->getParentLoop()) {
    all = build_.both(std::move(all), last_iteration(l));  // >= 0: some iteration reaches the block
    SmallVector<BasicBlock*, 4> exiting;
    l->getExitingBlocks(exiting);
    for (BasicBlock* e : exiting) maybe |= isa<SCEVCouldNotCompute>(a_.scev.getExitCount(l, e, ScalarEvolution::Exact));
  }
  const DomTreeNode* node = a_.dom.getNode(at);
  if (!node) return ExprBuilder::never();
  for (; node->getIDom(); node = node->getIDom()) {
    const BasicBlock *b = node->getBlock(), *d = node->getIDom()->getBlock();
    if (a_.postdom.dominates(b, d)) continue;
    const auto* branch = dyn_cast<BranchInst>(d->getTerminator());
    int taken = -1;
    if (branch && branch->isConditional())
      for (int i = 0; i < 2; i++)
        if (a_.dom.dominates(BasicBlockEdge(d, branch->getSuccessor(unsigned(i))), b)) taken = i;
    if (taken < 0) { maybe = true; continue; }
    const BasicBlock *next = branch->getSuccessor(unsigned(taken)), *other = branch->getSuccessor(unsigned(1 - taken));
    if (next != b && !a_.postdom.dominates(b, next)) maybe = true;
    const Loop* l = a_.loops.getLoopFor(d);
    if (l && !l->contains(next)) {  // b comes after the loop that ends here. All paths out of a loop with one exit lead to b
      if (l->getExitingBlock() != d) maybe = true;
      continue;
    }
    // The test of a loop around `at`: the number of iterations accounts for it, exactly or as a bound.
    if (l && !l->contains(other) && l->contains(at)) continue;
    all = build_.both(std::move(all), condition(branch->getCondition(), taken == 0));
  }
  all = seal(all);
  return maybe ? build_.both(std::move(all), {}) : all;
}

// ---- addresses ------------------------------------------------------------------------------------------------------------------------------

// Finds the one term of e that is a base address. False: none, or several.
bool Symbolic::split_root(const Expr& e, Address* out) const {
  int found = 0, plain_wide_slot = -1;
  bool other_wide = false;
  Expr root;
  for (const Expr& t : terms_of(e)) {
    if (t.kind != Expr::Sym) continue;
    Address a;
    if (t.c < build_.nslots()) {
      const Slot& s = info_.slots[size_t(t.c)];
      if (s.size != 8) continue;
      if (s.kind != ParamKind::Pointer) { other_wide |= plain_wide_slot >= 0; plain_wide_slot = int(t.c); continue; }
      a.space = Address::Global;
      a.slot = int32_t(t.c);
    } else if (t.c >= build_.opaque_base()) {
      const Value* v = opaque_[size_t(t.c - build_.opaque_base())];
      if (!v) { other_wide = true; continue; }
      if (v == f_.getArg(0)) a.space = Address::Params;
      else if (f_.arg_size() > 1 && v == f_.getArg(1)) a.space = Address::Shared;
      else if (isa<AllocaInst>(v)) a.space = Address::Private;
      else if (const auto* g = dyn_cast<GlobalVariable>(v)) {
        const auto it = std::find(info_.globals.begin(), info_.globals.end(), g->getName());
        if (it == info_.globals.end()) return false;
        a.space = Address::Global;
        a.global = int32_t(it - info_.globals.begin());
      } else { other_wide = true; continue; }
    } else continue;
    found++;
    *out = a;
    root = t;
  }
  if (found == 0 && plain_wide_slot >= 0 && !other_wide) {  // an integer used as an address, though nobody said so
    out->space = Address::Global;
    out->slot = plain_wide_slot;
    root = build_.sym(plain_wide_slot);
    found = 1;
  }
  if (found != 1) return false;
  out->offset = build_.sub(e, root);
  return true;
}

// Replaces values that come from a select or a phi by everything they may be.
bool Symbolic::alternatives(const Expr& e, const Expr& guard, int depth, std::vector<std::pair<Expr, Expr>>* out) {
  int64_t symbol = -1;
  const Value* chosen = nullptr;
  any_of(e, [&](const Expr& x) {
    if (x.kind != Expr::Sym || x.c < build_.opaque_base()) return false;
    const Value* v = opaque_[size_t(x.c - build_.opaque_base())];
    if (!v || !(isa<SelectInst>(v) || isa<PHINode>(v))) return false;
    symbol = x.c;
    chosen = v;
    return true;
  });
  if (!chosen) {
    for (const auto& [other, g] : *out)
      if (equal(other, e) && equal(g, guard)) return true;
    out->emplace_back(e, guard);
    return out->size() <= kMaxAlternatives;
  }
  if (depth > 6) return false;
  ScalarEvolution& se = a_.scev;
  const Loop* scope = a_.loops.getLoopFor(at_);
  const auto source = [&](const Value* v) { return translate(se.getSCEVAtScope(se.getSCEV(const_cast<Value*>(v)), scope)); };
  const auto continue_with = [&](const Expr& value, const Expr& when) {
    const Expr next = build_.replace(e, [&](const Expr& x) { return x.kind == Expr::Sym && x.c == symbol ? &value : nullptr; });
    return alternatives(next, build_.both(guard, when), depth + 1, out);
  };
  if (const auto* s = dyn_cast<SelectInst>(chosen))
    return continue_with(source(s->getTrueValue()), condition(s->getCondition(), true)) &&
           continue_with(source(s->getFalseValue()), condition(s->getCondition(), false));

  // Everything that flows into this phi through other phis and selects.
  SmallPtrSet<const Value*, 8> seen{chosen};
  std::vector<const Value*> work{chosen};
  std::vector<std::pair<const Value*, bool>> sources;  // value, does it come around a loop
  while (!work.empty()) {
    const Value* v = work.back();
    work.pop_back();
    const auto visit = [&](const Value* x, bool around) {
      if (isa<PHINode>(x) || isa<SelectInst>(x)) {
        if (seen.insert(x).second) work.push_back(x);
      } else sources.emplace_back(x, around);
    };
    if (const auto* s = dyn_cast<SelectInst>(v)) {
      visit(s->getTrueValue(), false);
      visit(s->getFalseValue(), false);
    } else
      for (const Value* x : cast<PHINode>(v)->incoming_values()) visit(x, header_phi(v, a_.loops) != nullptr);
    if (seen.size() > 16 || sources.size() > 16) return false;
  }
  // A pointer that is advanced by an irregular step keeps its root, but nothing is known about its offset. The same goes for a value that an earlier iteration
  // left behind, if it depends on the iteration: its counters and loaded values would be mistaken for those of the current one.
  bool irregular = false;
  std::vector<Expr> values;
  for (const auto& [v, around] : sources) {
    Expr x = source(v);
    bool cyclic = false;
    for (const Value* s : seen)
      if (const auto it = opaque_index_.find(s); it != opaque_index_.end()) cyclic |= contains_symbol(x, build_.opaque_base() + it->second);
    if (cyclic) {
      Address a;
      if (split_root(x, &a)) return false;  // yet another base address is added in the loop
      irregular = true;
      continue;
    }
    const auto varies = [this](const Expr& y) {
      if (y.kind == Expr::Loop) return true;
      if (y.kind != Expr::Sym || y.c < build_.opaque_base()) return false;
      const Value* w = opaque_[size_t(y.c - build_.opaque_base())];
      return !w || (isa<Instruction>(w) && !isa<AllocaInst>(w));
    };
    if (around && any_of(x, varies)) irregular = true;
    values.push_back(std::move(x));
  }
  if (values.empty()) return false;
  for (Expr& x : values) {
    if (irregular) x = build_.add(std::move(x), opaque(nullptr));
    if (!continue_with(x, {})) return false;
  }
  return true;
}

std::vector<Address> Symbolic::addresses(const Value* pointer, const BasicBlock* at) {
  enter(at);
  const Expr e = translate(a_.scev.getSCEVAtScope(a_.scev.getSCEV(const_cast<Value*>(pointer)), a_.loops.getLoopFor(at)));
  std::vector<std::pair<Expr, Expr>> list;
  if (!alternatives(e, ExprBuilder::always(), 0, &list)) list = {{e, ExprBuilder::always()}};
  std::vector<Address> out;
  for (const auto& [address, when] : list) {
    Address a;
    if (split_root(address, &a)) {
      a.offset = seal(a.offset);
      a.guard = seal(when);
      if (a.guard.kind == Expr::Const && a.guard.c < 0) continue;
    } else a = {};
    out.push_back(std::move(a));
  }
  return out;
}

}  // namespace gw::analysis
