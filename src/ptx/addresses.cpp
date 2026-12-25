#include "ptx/addresses.h"

#include <llvm/ADT/MapVector.h>
#include <llvm/ADT/SetVector.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>
#include <llvm/Transforms/Utils/BasicBlockUtils.h>
#include <llvm/Transforms/Utils/Local.h>

#include <map>

namespace gw::ptx {
namespace {

using llvm::Instruction;
using llvm::Value;

// ---- loads of parameters ----

bool is_kernel(const llvm::Function& f) { return !f.hasInternalLinkage() && f.arg_size() == 2; }

// Each (offset, type) of the parameter block is loaded once, in the entry block. The block is readable as a whole, so that loading early is safe.
bool hoist_parameter_loads(llvm::Function& f) {
  if (!is_kernel(f)) return false;
  const llvm::DataLayout& layout = f.getParent()->getDataLayout();
  std::map<std::pair<int64_t, llvm::Type*>, llvm::SmallVector<llvm::LoadInst*, 2>> loads;
  for (Instruction& i : llvm::instructions(f)) {
    auto* const load = llvm::dyn_cast<llvm::LoadInst>(&i);
    if (!load || load->isVolatile()) continue;
    llvm::APInt offset(64, 0);
    if (load->getPointerOperand()->stripAndAccumulateConstantOffsets(layout, offset, true) != f.getArg(0)) continue;
    loads[{offset.getSExtValue(), load->getType()}].push_back(load);
  }
  bool changed = false;
  for (auto& [key, same] : loads) {
    if (same.size() == 1 && same[0]->getParent() == &f.getEntryBlock()) continue;
    llvm::BasicBlock& entry = f.getEntryBlock();
    llvm::IRBuilder<> b(&entry, entry.getFirstNonPHIOrDbgOrAlloca());  // before every use, also those in this block
    Value* const p = key.first ? b.CreateConstGEP1_64(b.getInt8Ty(), f.getArg(0), uint64_t(key.first)) : f.getArg(0);
    llvm::LoadInst* const once = b.CreateAlignedLoad(key.second, p, same[0]->getAlign());
    once->setMetadata(llvm::LLVMContext::MD_invariant_load, llvm::MDNode::get(f.getContext(), {}));
    for (llvm::LoadInst* load : same) {
      load->replaceAllUsesWith(once);
      llvm::RecursivelyDeleteTriviallyDeadInstructions(load);
    }
    changed = true;
  }
  return changed;
}

// ---- roots ----

// Where an integer that is used as an address starts from.
struct Root {
  enum Rank : uint8_t {
    Unknown,                         // not computed yet: anything is still possible
    NoAddress,                       // an index or offset
    Merged,                          // a phi or select whose inputs start from different places: a root of its own
    Loaded,                          // a 64-bit value from memory or a call
    Parameter,                       // a 64-bit value from the parameter block
    Object,                          // ptrtoint of a pointer: %shared, an alloca, a variable, the result of malloc
  };
  Rank rank = Unknown;
  Value* value = nullptr;            // the integer; for an Object the pointer
  bool operator==(const Root&) const = default;
};

class AddressRebuilder {
 public:
  explicit AddressRebuilder(llvm::Function& f) : f_(f), i64_(llvm::Type::getInt64Ty(f.getContext())) {}

  bool run() {
    llvm::SmallVector<llvm::IntToPtrInst*, 16> casts;
    for (Instruction& i : llvm::instructions(f_)) {
      auto* const cast = llvm::dyn_cast<llvm::IntToPtrInst>(&i);
      if (cast && cast->getSrcTy() == i64_) casts.push_back(cast);
    }
    for (llvm::IntToPtrInst* cast : casts) collect(cast->getOperand(0));
    if (values_.empty() || !solve()) return false;

    bool changed = false;
    for (llvm::IntToPtrInst* cast : casts) changed |= rewrite(cast);
    retire_old_phis();
    llvm::RecursivelyDeleteTriviallyDeadInstructionsPermissive(dead_);
    return changed;
  }

 private:
  static unsigned opcode(const Value* v) { return llvm::Operator::getOpcode(v); }

  // The values the root of v depends on.
  void collect(Value* v) {
    llvm::SmallVector<Value*, 16> work{v};
    while (!work.empty()) {
      Value* const x = work.pop_back_val();
      if (x->getType() != i64_ || !values_.insert(x)) continue;
      const auto* const op = llvm::dyn_cast<llvm::Operator>(x);
      if (!op) continue;
      switch (op->getOpcode()) {
        case Instruction::Add: case Instruction::PHI: work.append(op->op_begin(), op->op_end()); break;
        case Instruction::Sub: work.push_back(op->getOperand(0)); break;
        case Instruction::Select: work.push_back(op->getOperand(1)); work.push_back(op->getOperand(2)); break;
        default: break;
      }
    }
  }

  // Optimistic data flow: a phi takes the root of its inputs until two of them disagree. Then it is a root itself, for good.
  bool solve() {
    for (int round = 0; round < 64; round++) {
      bool changed = false;
      for (Value* v : values_) {
        const Root r = evaluate(v);
        Root& known = roots_[v];
        if (r == known) continue;
        known = r;
        changed = true;
      }
      if (!changed) return true;
    }
    return false;                    // give up rather than work with half a solution
  }

  Root evaluate(Value* v) {
    const auto* const op = llvm::dyn_cast<llvm::Operator>(v);
    if (!op) return {llvm::isa<llvm::Argument>(v) ? Root::Loaded : Root::NoAddress, v};
    switch (op->getOpcode()) {
      case Instruction::PtrToInt: return {Root::Object, op->getOperand(0)};
      case Instruction::Add: {
        const Root a = roots_[op->getOperand(0)], b = roots_[op->getOperand(1)];
        if (a.rank == Root::Unknown || b.rank == Root::Unknown) return {};
        const Root best = b.rank > a.rank ? b : a;
        return best.rank == Root::NoAddress ? Root{Root::NoAddress, v} : best;
      }
      case Instruction::Sub: {
        const Root a = roots_[op->getOperand(0)];
        return a.rank == Root::NoAddress ? Root{Root::NoAddress, v} : a;
      }
      case Instruction::PHI: return merge(v, llvm::to_vector_of<Value*>(llvm::cast<llvm::PHINode>(v)->incoming_values()));
      case Instruction::Select: return merge(v, {op->getOperand(1), op->getOperand(2)});
      case Instruction::Load: {
        const auto* const load = llvm::cast<llvm::LoadInst>(v);
        return {is_kernel(f_) && llvm::getUnderlyingObject(load->getPointerOperand()) == f_.getArg(0) ? Root::Parameter : Root::Loaded, v};
      }
      case Instruction::Call: case Instruction::ExtractValue: return {Root::Loaded, v};
      default: return {Root::NoAddress, v};
    }
  }

  Root merge(Value* v, llvm::ArrayRef<Value*> inputs) {
    const Root self{Root::Merged, v};
    if (roots_[v] == self) return self;
    Root common;
    for (Value* input : inputs) {
      const Root r = roots_[input];
      if (r.rank == Root::Unknown) continue;
      if (r.rank == Root::NoAddress) return self;
      if (common.rank != Root::Unknown && !(common == r)) return self;
      common = r;
    }
    return common;
  }

  // ---- rewriting ----

  // v minus its root. Built next to the instructions that compute v, which dominate everything that needs it.
  Value* offset(Value* v) {
    const Root root = roots_[v];
    if (is_root(v, root)) return llvm::ConstantInt::get(i64_, 0);
    if (const auto it = offsets_.find(v); it != offsets_.end()) return it->second;
    auto* const op = llvm::cast<llvm::Operator>(v);
    if (auto* const phi = llvm::dyn_cast<llvm::PHINode>(v)) {
      llvm::PHINode* const n = llvm::PHINode::Create(i64_, phi->getNumIncomingValues(), phi->getName() + ".offset", phi);
      offsets_[v] = n;               // before the inputs: they may refer to it
      for (unsigned i = 0; i < phi->getNumIncomingValues(); i++) n->addIncoming(offset(phi->getIncomingValue(i)), phi->getIncomingBlock(i));
      old_phis_.push_back(phi);
      return n;
    }
    llvm::IRBuilder<> b(f_.getContext());
    if (auto* const inst = llvm::dyn_cast<Instruction>(v)) b.SetInsertPoint(inst);
    Value* r;
    switch (op->getOpcode()) {
      case Instruction::Add: {
        const bool first = roots_[op->getOperand(0)] == root;
        Value* const base = offset(op->getOperand(first ? 0 : 1));
        r = add(b, base, op->getOperand(first ? 1 : 0));
        break;
      }
      case Instruction::Sub: r = b.CreateSub(offset(op->getOperand(0)), op->getOperand(1)); break;
      default: {                     // select
        Value* const on_true = offset(op->getOperand(1));
        r = b.CreateSelect(op->getOperand(0), on_true, offset(op->getOperand(2)));
        break;
      }
    }
    return offsets_[v] = r;
  }

  static Value* add(llvm::IRBuilder<>& b, Value* x, Value* y) {
    const auto is_zero = [](Value* v) { return llvm::isa<llvm::ConstantInt>(v) && llvm::cast<llvm::ConstantInt>(v)->isZero(); };
    return is_zero(x) ? y : is_zero(y) ? x : b.CreateAdd(x, y);
  }

  static bool is_root(Value* v, const Root& root) {
    return root.rank == Root::Object ? opcode(v) == Instruction::PtrToInt : root.value == v;
  }

  // The root as a pointer, made once, right behind its definition.
  Value* base_pointer(const Root& root) {
    if (root.rank == Root::Object) return root.value;
    Value*& p = bases_[root.value];
    if (p) return p;
    llvm::IRBuilder<> b(f_.getContext());
    if (auto* const inst = llvm::dyn_cast<Instruction>(root.value)) {
      b.SetInsertPoint(inst->getParent(), llvm::isa<llvm::PHINode>(inst) ? inst->getParent()->getFirstInsertionPt() : std::next(inst->getIterator()));
    } else {
      b.SetInsertPoint(&f_.getEntryBlock(), f_.getEntryBlock().getFirstInsertionPt());
    }
    return p = b.CreateIntToPtr(root.value, llvm::PointerType::getUnqual(f_.getContext()));
  }

  bool rewrite(llvm::IntToPtrInst* cast) {
    Value* const v = cast->getOperand(0);
    const Root root = roots_[v];
    if (root.rank <= Root::NoAddress || bases_[root.value] == cast) return false;
    if (is_root(v, root) && root.rank != Root::Object && !bases_[root.value] && !llvm::isa<llvm::PHINode>(v)) {
      // Already in the wanted form. Keep it as the base if it stands right behind the root, where it dominates all other uses.
      const auto* const inst = llvm::dyn_cast<Instruction>(v);
      if (inst && inst->getNextNode() == cast) {
        bases_[root.value] = cast;
        return false;
      }
    }
    Value* p = base_pointer(root);
    Value* const by = offset(v);
    const auto* const constant = llvm::dyn_cast<llvm::ConstantInt>(by);
    if (!constant || !constant->isZero()) {
      llvm::IRBuilder<> b(cast);
      p = b.CreateGEP(b.getInt8Ty(), p, by);
    }
    cast->replaceAllUsesWith(p);
    dead_.push_back(cast);
    return true;
  }

  // The integer phis that now have an offset phi beside them: whatever still uses them gets root + offset, so that a loop keeps one counter.
  void retire_old_phis() {
    for (llvm::PHINode* phi : old_phis_) {
      const Root root = roots_[phi];
      if (!phi->use_empty()) {
        llvm::IRBuilder<> b(phi->getParent(), phi->getParent()->getFirstInsertionPt());
        Value* const start = root.rank == Root::Object ? b.CreatePtrToInt(root.value, i64_) : root.value;
        phi->replaceAllUsesWith(b.CreateAdd(start, offsets_[phi]));
      }
      dead_.push_back(phi);
    }
  }

  llvm::Function& f_;
  llvm::Type* const i64_;
  llvm::SetVector<Value*> values_;
  llvm::DenseMap<Value*, Root> roots_;
  llvm::DenseMap<Value*, Value*> offsets_, bases_;
  llvm::SmallVector<llvm::PHINode*, 8> old_phis_;
  llvm::SmallVector<llvm::WeakTrackingVH, 16> dead_;  // deleted at the end: a new value at the address of a deleted one would inherit its root
};

// The blocks that lowering put in front and between are chains; one block each is easier to read and to analyse.
void merge_chains(llvm::Function& f) {
  for (llvm::BasicBlock& block : llvm::make_early_inc_range(f)) {
    if (&block != &f.getEntryBlock()) llvm::MergeBlockIntoPredecessor(&block);
  }
}

}  // namespace

bool rebuild_addresses(llvm::Function& f) {
  const bool hoisted = hoist_parameter_loads(f);
  const bool rebuilt = AddressRebuilder(f).run();
  merge_chains(f);
  return hoisted || rebuilt;
}

}  // namespace gw::ptx
