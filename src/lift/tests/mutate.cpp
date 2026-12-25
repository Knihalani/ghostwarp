// Random changes to a kernel, as a careless programmer would make them: an index off by one, the wrong operator, swapped operands, another variable.
#include <llvm/IR/Constants.h>
#include <llvm/IR/Dominators.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <random>

#include "corpus.h"
#include "corpus_impl.h"

namespace gwt {
namespace {

using namespace llvm;

class Mutator {
 public:
  Mutator(Function& f, uint64_t seed) : f_(f), random_(seed) {}
  // One change; false if the chosen place allows none.
  bool change() {
    std::vector<Instruction*> all;
    for (Instruction& i : instructions(f_))
      if (!is_slot(&i)) all.push_back(&i);
    Instruction* const i = all[pick(all.size())];
    switch (pick(4)) {
      case 0: return other_operator(i);
      case 1: return other_constant(i);
      case 2: return swap(i);
      default: return other_value(i);
    }
  }

 private:
  size_t pick(size_t n) { return size_t(random_() % n); }
  template <class T, size_t N> T one_of(const T (&list)[N]) { return list[pick(N)]; }
  // Loads of parameters keep canonical form.
  static bool is_slot(const Instruction* i) {
    const auto* l = dyn_cast<LoadInst>(i);
    const Value* const p = l ? l->getPointerOperand() : isa<GetElementPtrInst>(i) ? i->getOperand(0) : nullptr;
    return p && p->stripInBoundsConstantOffsets() == i->getFunction()->getArg(0);
  }

  bool other_operator(Instruction* i) {
    if (auto* b = dyn_cast<BinaryOperator>(i)) {
      static constexpr Instruction::BinaryOps kInteger[] = {Instruction::Add, Instruction::Sub, Instruction::Mul, Instruction::And, Instruction::Or, Instruction::Xor};
      static constexpr Instruction::BinaryOps kFloat[] = {Instruction::FAdd, Instruction::FSub, Instruction::FMul};
      const auto op = b->getType()->isFloatingPointTy() ? one_of(kFloat) : one_of(kInteger);
      if (op == b->getOpcode() || b->getType()->isIntegerTy(1)) return false;
      BinaryOperator* const n = BinaryOperator::Create(op, b->getOperand(0), b->getOperand(1), "", b);
      b->replaceAllUsesWith(n);
      b->eraseFromParent();
      return true;
    }
    if (auto* c = dyn_cast<CmpInst>(i)) {
      const auto before = c->getPredicate();
      if (isa<FCmpInst>(c)) c->setPredicate(one_of({CmpInst::FCMP_OLT, CmpInst::FCMP_OLE, CmpInst::FCMP_OGT, CmpInst::FCMP_UGT, CmpInst::FCMP_OEQ, CmpInst::FCMP_UNE}));
      else c->setPredicate(one_of({CmpInst::ICMP_EQ, CmpInst::ICMP_NE, CmpInst::ICMP_SLT, CmpInst::ICMP_SLE, CmpInst::ICMP_SGT, CmpInst::ICMP_SGE, CmpInst::ICMP_ULT, CmpInst::ICMP_UGT}));
      return c->getPredicate() != before;
    }
    if (auto* a = dyn_cast<AtomicRMWInst>(i); a && a->getType()->isIntegerTy()) {
      const auto before = a->getOperation();
      a->setOperation(one_of({AtomicRMWInst::Add, AtomicRMWInst::Sub, AtomicRMWInst::And, AtomicRMWInst::Or, AtomicRMWInst::Max, AtomicRMWInst::UMin, AtomicRMWInst::Xchg}));
      return a->getOperation() != before;
    }
    return false;
  }
  bool other_constant(Instruction* i) {
    if (isa<PHINode>(i) && pick(2)) return false;
    std::vector<unsigned> places;
    for (unsigned k = 0; k < i->getNumOperands(); k++)
      if (isa<ConstantInt>(i->getOperand(k)) || isa<ConstantFP>(i->getOperand(k))) places.push_back(k);
    if (places.empty() || isa<CallInst>(i) || isa<BranchInst>(i)) return false;
    const unsigned k = places[pick(places.size())];
    if (const auto* c = dyn_cast<ConstantFP>(i->getOperand(k))) {
      i->setOperand(k, ConstantFP::get(c->getType(), one_of({0.0, -0.0, 1.0, 0.5, -1.0})));
      return true;
    }
    const auto* c = cast<ConstantInt>(i->getOperand(k));
    if (c->getBitWidth() < 8 || c->getBitWidth() > 64) return false;
    int64_t v = c->getSExtValue() + one_of({-4, -1, 1, 4});
    if (i->isShift()) v &= int64_t(c->getBitWidth()) - 1;
    i->setOperand(k, ConstantInt::getSigned(c->getType(), v));
    return true;
  }
  bool swap(Instruction* i) {
    if (auto* b = dyn_cast<BranchInst>(i)) {
      if (!b->isConditional()) return false;
      b->swapSuccessors();
      return true;
    }
    const unsigned first = isa<SelectInst>(i) ? 1 : 0;
    if (!(isa<SelectInst>(i) || isa<BinaryOperator>(i) || isa<CmpInst>(i)) || i->isShift()) return false;
    Value* const a = i->getOperand(first);
    i->setOperand(first, i->getOperand(first + 1));
    i->setOperand(first + 1, a);
    return true;
  }
  // Another value of the same type that is available there.
  bool other_value(Instruction* i) {
    if (i->getNumOperands() == 0 || isa<CallInst>(i) || isa<PHINode>(i) || i->isShift()) return false;
    const unsigned k = unsigned(pick(i->getNumOperands()));
    const Value* const old = i->getOperand(k);
    if (isa<BasicBlock>(old) || old->getType()->isPointerTy()) return false;
    const DominatorTree dominators(f_);
    std::vector<Value*> candidates;
    for (Instruction& x : instructions(f_))
      if (x.getType() == old->getType() && &x != old && &x != i && dominators.dominates(&x, i)) candidates.push_back(&x);
    if (candidates.empty()) return false;
    i->setOperand(k, candidates[pick(candidates.size())]);
    return true;
  }

  Function& f_;
  std::mt19937_64 random_;
};

}  // namespace

std::unique_ptr<Corpus> Corpus::mutant(const std::string& kernel, uint64_t seed, std::string* what) const {
  std::unique_ptr<Corpus> m(new Corpus);
  m->p_->metered = true;
  m->p_->module = parse_ir(p_->canonical_text(), m->p_->context);
  Module& module = *m->p_->module;
  std::vector<Function*> others;
  for (Function& f : module)
    if (!f.isDeclaration() && f.getName() != kernel) others.push_back(&f);
  for (Function* f : others) f->eraseFromParent();
  Function& f = *module.getFunction(kernel);
  // The changes may break what flags and metadata promise, and broken promises are undefined behaviour.
  const unsigned kept[] = {LLVMContext::MD_invariant_load};
  for (Instruction& i : instructions(f)) {
    i.dropPoisonGeneratingFlags();
    i.dropUnknownNonDebugMetadata(kept);
  }
  const std::string before = m->text(kernel);
  Mutator mutator(f, seed);
  std::mt19937_64 random(seed ^ 0x9e3779b97f4a7c15);
  for (int changes = 1 + int(random() % 2), tries = 0; changes > 0 && tries < 200; tries++) changes -= mutator.change();
  if (verifyFunction(f)) return nullptr;
  *what = m->text(kernel);
  if (*what == before) return nullptr;
  raw_string_ostream out(m->p_->text);
  module.print(out, nullptr);
  out.flush();
  return m;
}

}  // namespace gwt
