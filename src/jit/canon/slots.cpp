// slots.cpp - scalars that are constant during a launch, and position functions. See canon.h.
#include <llvm/ADT/MapVector.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/Transforms/Utils/Local.h>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>

#include "jit/canon/canon.h"

namespace gw::jit::canon {
using namespace llvm;

namespace {
StringRef const_md() { return {ir::kConstMD.data(), ir::kConstMD.size()}; }

bool slot_size(uint64_t n) { return n == 1 || n == 2 || n == 4 || n == 8; }

// Position functions, in the order in which missing ones are added to the entry block.
bool is_position(ir::Intr id) { return id >= ir::Intr::Tid && id <= ir::Intr::SharedSize; }

// tid < 1024 and so on: limits the engine enforces for every launch. {0, 0}: nothing known.
std::pair<uint64_t, uint64_t> position_range(ir::Intr id) {
  using ir::Intr;
  switch (id) {
    case Intr::Tid: return {0, 1024};
    case Intr::Ntid: return {1, 1025};
    case Intr::Ctaid: return {0, 0x7FFFFFFF};
    case Intr::Nctaid: return {1, 0x80000000};
    case Intr::LaneId: return {0, 32};
    case Intr::WarpId: return {0, 32};
    case Intr::NWarpId: return {1, 33};
    default: return {0, 0};
  }
}

// The arguments of a sum, seen through nested additions that serve no other purpose.
void addends(Value* v, SmallVectorImpl<Value*>* out, bool root = true) {
  auto* add = dyn_cast<BinaryOperator>(v);
  if (add && add->getOpcode() == Instruction::Add && (root || add->hasOneUse()) && out->size() < 16) {
    addends(add->getOperand(0), out, false);
    addends(add->getOperand(1), out, false);
  } else {
    out->push_back(v);
  }
}
Value* strip_extension(Value* v) { return isa<ZExtInst, SExtInst>(v) ? cast<Instruction>(v)->getOperand(0) : v; }
bool is_call(Value* v, ir::Intr id, int axis) {
  const ir::IntrInfo i = intrinsic_of(*v);
  return i.id == id && i.axis == axis;
}
// ctaid * ntid of one axis, in 32 bits or as a widening product.
bool is_block_start(Value* v, int axis) {
  auto* m = dyn_cast<BinaryOperator>(strip_extension(v));
  if (!m || m->getOpcode() != Instruction::Mul) return false;
  Value *l = strip_extension(m->getOperand(0)), *r = strip_extension(m->getOperand(1));
  return (is_call(l, ir::Intr::Ctaid, axis) && is_call(r, ir::Intr::Ntid, axis)) || (is_call(r, ir::Intr::Ctaid, axis) && is_call(l, ir::Intr::Ntid, axis));
}
}  // namespace

bool is_const_load(const Instruction& i) { return isa<LoadInst>(i) && i.getMetadata(const_md()) != nullptr; }

std::optional<FixedLoad> fixed_load(const Instruction& i, const Function& f) {
  const auto* l = dyn_cast<LoadInst>(&i);
  if (!l || l->isVolatile() || l->isAtomic()) return std::nullopt;
  const DataLayout& dl = f.getParent()->getDataLayout();
  APInt offset(64, 0);
  const Value* base = l->getPointerOperand()->stripAndAccumulateConstantOffsets(dl, offset, true);
  const TypeSize size = dl.getTypeStoreSize(l->getType());
  if (offset.isNegative() || size.isScalable()) return std::nullopt;
  FixedLoad r{nullptr, offset.getZExtValue(), uint32_t(size.getFixedValue())};
  if (f.arg_size() == 2 && base == f.getArg(0)) return r;
  r.variable = dyn_cast<GlobalVariable>(base);
  if (r.variable && is_const_load(*l)) return r;
  return std::nullopt;
}

gwResult hoist_slots(Function& f, std::string* why) {
  LLVMContext& c = f.getContext();
  const DataLayout& dl = f.getParent()->getDataLayout();
  struct Group { SmallVector<LoadInst*, 2> loads; const GlobalVariable* variable; uint64_t offset; uint32_t size; };
  // Sorted like KernelInfo::slots. The name of a variable determines its index.
  std::map<std::tuple<bool, std::string, uint64_t, uint32_t>, Group> slots;
  MapVector<StringRef, CallInst*> positions;
  std::vector<LoadInst*> wide;
  for (Instruction& i : instructions(f)) {
    if (isa<LoadInst>(i) && address_root(cast<LoadInst>(i).getPointerOperand()) == f.getArg(0)) {
      i.setMetadata(LLVMContext::MD_invariant_load, MDNode::get(c, {}));  // memcpy of a struct parameter leaves loads without it
    }
    const std::optional<FixedLoad> s = fixed_load(i, f);
    if (!s) continue;
    if (!slot_size(s->size)) { wide.push_back(cast<LoadInst>(&i)); continue; }
    Group& g = slots[{s->variable != nullptr, s->variable ? s->variable->getName().str() : "", s->offset, s->size}];
    g.loads.push_back(cast<LoadInst>(&i));
    g.variable = s->variable; g.offset = s->offset; g.size = s->size;
  }
  if (!wide.empty()) {
    // <4 x float> and the like: element by element, then once more.
    for (LoadInst* l : wide) {
      auto* v = dyn_cast<FixedVectorType>(l->getType());
      const uint64_t element = v ? dl.getTypeStoreSize(v->getElementType()).getFixedValue() : 0;
      if (!v || !slot_size(element) || dl.getTypeSizeInBits(v->getElementType()) != element * 8) { *why = "parameter load of an unusual type"; return GW_ERROR_NOT_SUPPORTED; }
      IRBuilder<> b(l);
      Value* all = PoisonValue::get(v);
      for (unsigned k = 0; k < v->getNumElements(); k++) {
        Value* p = b.CreateGEP(b.getInt8Ty(), l->getPointerOperand(), b.getInt64(k * element));
        LoadInst* e = b.CreateAlignedLoad(v->getElementType(), p, commonAlignment(l->getAlign(), k * element));
        e->copyMetadata(*l);
        all = b.CreateInsertElement(all, e, k);
      }
      l->replaceAllUsesWith(all);
      l->eraseFromParent();
    }
    return hoist_slots(f, why);
  }

  // Loads and allocas first, then positions, then everything else.
  BasicBlock& entry = f.getEntryBlock();
  Instruction* top = &entry.front();
  while (isa<AllocaInst>(top)) top = top->getNextNode();
  auto* anchor = new FreezeInst(ConstantInt::getFalse(c), "", top);  // marks the place while the loads around it are deleted
  IRBuilder<> b(anchor);
  SmallVector<WeakTrackingVH, 16> dead;
  for (auto& [key, g] : slots) {
    // One type for all loads if they agree, else an integer.
    Type* type = g.loads.front()->getType();
    for (LoadInst* l : g.loads) if (l->getType() != type) type = b.getIntNTy(g.size * 8);
    if (type->isPointerTy()) type = b.getInt64Ty();
    Value* base = g.variable ? const_cast<GlobalVariable*>(g.variable) : static_cast<Value*>(f.getArg(0));
    Value* p = g.offset ? b.CreateConstGEP1_64(b.getInt8Ty(), base, g.offset) : base;
    LoadInst* n = b.CreateAlignedLoad(type, p, commonAlignment(Align(8), g.offset | g.size));
    n->takeName(g.loads.front());
    n->setMetadata(LLVMContext::MD_invariant_load, MDNode::get(c, {}));
    if (g.variable) n->setMetadata(const_md(), MDNode::get(c, {}));
    for (LoadInst* l : g.loads) {
      IRBuilder<> at(n->getNextNode());
      Value* v = n;
      if (l->getType() != type) v = l->getType()->isPointerTy() ? at.CreateIntToPtr(n, l->getType()) : at.CreateBitCast(n, l->getType());
      l->replaceAllUsesWith(v);
      dead.push_back(l);
    }
  }
  RecursivelyDeleteTriviallyDeadInstructionsPermissive(dead);

  // One call per position function. A call in the entry block stays where it is if nothing needs it earlier.
  SmallVector<CallInst*, 16> duplicates;
  for (Instruction& i : instructions(f)) {
    if (!is_position(intrinsic_of(i).id)) continue;
    auto* call = cast<CallInst>(&i);
    auto [it, fresh] = positions.insert({call->getCalledFunction()->getName(), call});
    if (!fresh) duplicates.push_back(call);
  }
  for (auto& [name, call] : positions) {
    if (call->getParent() != &entry) call->moveBefore(anchor);
    const auto [lo, hi] = position_range(intrinsic_of(*call).id);
    if (hi) call->setMetadata(LLVMContext::MD_range, MDNode::get(c, {ConstantAsMetadata::get(b.getInt32(lo)), ConstantAsMetadata::get(b.getInt32(hi))}));
  }
  for (CallInst* d : duplicates) {
    CallInst* first = positions[d->getCalledFunction()->getName()];
    // Both in the entry block: walk order is block order, so the first one dominates. Elsewhere the first one was moved to the top.
    d->replaceAllUsesWith(first);
    d->eraseFromParent();
  }
  anchor->eraseFromParent();
  return GW_OK;
}

bool gather_global_ids(Function& f) {
  bool changed = false;
  SmallVector<BinaryOperator*, 16> sums;
  for (Instruction& i : instructions(f)) {
    auto* add = dyn_cast<BinaryOperator>(&i);
    if (!add || add->getOpcode() != Instruction::Add) continue;
    // Only whole sums: an addition that feeds nothing but another addition is a part of that one.
    const bool part = add->hasOneUse() && isa<BinaryOperator>(add->user_back()) && cast<BinaryOperator>(add->user_back())->getOpcode() == Instruction::Add;
    if (!part) sums.push_back(add);
  }
  for (BinaryOperator* root : sums) {
    SmallVector<Value*, 8> parts;
    addends(root, &parts);
    if (parts.size() < 2) continue;
    for (int axis = 0; axis < 3; axis++) {
      auto tid = find_if(parts, [&](Value* v) { return is_call(strip_extension(v), ir::Intr::Tid, axis); });
      auto start = find_if(parts, [&](Value* v) { return is_block_start(v, axis); });
      if (tid == parts.end() || start == parts.end()) continue;
      const bool wide = root->getType()->isIntegerTy(64);
      if (!wide && !root->getType()->isIntegerTy(32)) continue;
      // Already one 32-bit addition of the two?
      const bool together = !wide && any_of((*tid)->users(), [&](User* u) {
        auto* add = dyn_cast<BinaryOperator>(u);
        return add && add->getOpcode() == Instruction::Add && is_contained(add->operands(), *start);
      });
      if (together) continue;
      IRBuilder<> b(root);
      auto* product = cast<BinaryOperator>(strip_extension(*start));
      Value* ctaid = strip_extension(product->getOperand(0));
      Value* ntid = strip_extension(product->getOperand(1));
      Value* narrow = product->getType()->isIntegerTy(32) ? product : b.CreateMul(ctaid, ntid);
      // No launch has more than 2^31 threads along an axis, so the 32-bit sum is exact and extending it afterwards is the same.
      Value* gid = b.CreateAdd(narrow, strip_extension(*tid));
      if (wide) gid = b.CreateZExt(gid, root->getType());
      Value* sum = gid;
      for (auto it = parts.begin(); it != parts.end(); ++it) if (it != tid && it != start) sum = b.CreateAdd(sum, *it);
      root->replaceAllUsesWith(sum);
      changed = true;
      break;  // the parts are stale; another round handles a second axis in the same sum
    }
  }
  return changed;
}

void list_slots(const Function& f, KernelInfo* info) {
  const Module& m = *f.getParent();
  info->globals.clear();
  for (const GlobalVariable& g : m.globals()) info->globals.push_back(g.getName().str());
  std::sort(info->globals.begin(), info->globals.end());

  // Slots that are roots of addresses: of accesses, and of pointers handed to functions.
  std::set<const Value*> pointers;
  for (const Function& any : m) {
    for (const Instruction& i : instructions(any)) {
      for (const Use& u : i.operands()) if (u->getType()->isPtrOrPtrVectorTy()) pointers.insert(address_root(u.get()));
    }
  }
  info->slots.clear();
  for (const Instruction& i : f.getEntryBlock()) {
    const std::optional<FixedLoad> l = fixed_load(i, f);
    if (!l) continue;
    Slot s;
    s.size = uint8_t(l->size);
    s.offset = uint32_t(l->offset);
    if (l->variable) {
      s.source = Slot::Const;
      const auto at = std::lower_bound(info->globals.begin(), info->globals.end(), l->variable->getName().str());
      s.index = uint16_t(at - info->globals.begin());
    } else {
      for (size_t p = 0; p < info->params.size(); p++) {
        if (info->params[p].offset <= s.offset && s.offset < info->params[p].offset + info->params[p].size) s.index = uint16_t(p);
      }
    }
    auto used_as = [&](auto... opcodes) {
      return any_of(i.users(), [&](const User* u) { auto* n = dyn_cast<Instruction>(u); return n && ((n->getOpcode() == opcodes) || ...); });
    };
    const bool is_signed = used_as(Instruction::SExt, Instruction::SIToFP, Instruction::SDiv, Instruction::AShr) ||
                           any_of(i.users(), [](const User* u) { auto* n = dyn_cast<ICmpInst>(u); return n && n->isSigned(); });
    if (pointers.count(&i)) s.kind = ParamKind::Pointer;
    else if (i.getType()->isFloatingPointTy()) s.kind = ParamKind::Float;
    else s.kind = is_signed ? ParamKind::Int : ParamKind::UInt;
    if (s.kind == ParamKind::Pointer && s.source == Slot::Param) {
      ParamInfo& p = info->params[s.index];
      if (p.offset == s.offset && p.size == s.size) p.kind = ParamKind::Pointer;
    }
    info->slots.push_back(s);
  }
  std::sort(info->slots.begin(), info->slots.end(), [](const Slot& a, const Slot& b) {
    return std::tuple(a.source, a.index, a.offset, a.size) < std::tuple(b.source, b.index, b.offset, b.size);
  });
}

}  // namespace gw::jit::canon
