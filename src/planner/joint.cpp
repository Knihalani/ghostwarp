#include "planner/joint.h"

#include <llvm/ADT/SmallPtrSet.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include "jit/engine.h"

namespace gw::planner {
namespace {

using namespace llvm;

// The loads of the parameter word at `offset` of the block that starts at `params`.
void find_loads(Value* params, uint64_t offset, uint32_t bytes, const DataLayout& dl, SmallVectorImpl<LoadInst*>* out) {
  for (User* u : params->users()) {
    if (auto* load = dyn_cast<LoadInst>(u); load && offset == 0 && dl.getTypeStoreSize(load->getType()) == bytes) out->push_back(load);
    auto* gep = dyn_cast<GetElementPtrInst>(u);
    if (!gep || gep->getPointerOperand() != params) continue;
    APInt at(64, 0);
    if (gep->accumulateConstantOffset(dl, at) && at.getZExtValue() <= offset) find_loads(gep, offset - at.getZExtValue(), bytes, dl, out);
  }
}

// Collects the memory accesses whose address is computed from `root` and from nothing else that is a pointer. False if root is used in any other way.
bool find_accesses(Value* root, uint32_t bytes, const DataLayout& dl, SmallPtrSetImpl<Value*>* seen, SmallVectorImpl<Instruction*>* out) {
  if (!seen->insert(root).second) return true;
  for (User* u : root->users()) {
    if (auto* load = dyn_cast<LoadInst>(u)) {
      if (!load->isSimple() || dl.getTypeStoreSize(load->getType()) != bytes) return false;
      out->push_back(load);
    } else if (auto* store = dyn_cast<StoreInst>(u)) {
      if (!store->isSimple() || store->getValueOperand() == root || dl.getTypeStoreSize(store->getValueOperand()->getType()) != bytes) return false;
      out->push_back(store);
    } else if (auto* gep = dyn_cast<GetElementPtrInst>(u)) {
      if (gep->getPointerOperand() != root || !find_accesses(gep, bytes, dl, seen, out)) return false;
    } else if (auto* op = dyn_cast<BinaryOperator>(u)) {
      const bool address = op->getOpcode() == Instruction::Add || (op->getOpcode() == Instruction::Sub && op->getOperand(1) != root);
      if (!address || !find_accesses(op, bytes, dl, seen, out)) return false;
    } else if (isa<IntToPtrInst>(u) || isa<BitCastInst>(u) || isa<FreezeInst>(u)) {
      if (!find_accesses(u, bytes, dl, seen, out)) return false;
    } else {
      return false;
    }
  }
  return true;
}

gwResult not_supported(std::string why) { return set_error({GW_ERROR_NOT_SUPPORTED, "joint kernel: " + std::move(why)}); }

}  // namespace

uint32_t JointSpec::param_offset(size_t part) const {
  uint32_t at = 0;
  for (size_t i = 0; i < part; i++) at += (infos[i]->param_bytes + 15) & ~15u;
  return at;
}

std::string JointSpec::key() const {
  std::string k = "joint";
  for (uint32_t b : cell_bytes) k += ":" + std::to_string(b);
  for (const PrivateSlot& p : private_slots) k += "/" + std::to_string(p.part) + "," + std::to_string(p.slot) + "," + std::to_string(p.cell);
  return k;
}

gwResult build_joint(Module& m, std::span<Function* const> parts, const JointSpec& spec, KernelInfo* info) {
  if (parts.empty() || parts.size() != spec.infos.size()) return not_supported("wrong number of parts");
  LLVMContext& ctx = m.getContext();
  const DataLayout& dl = m.getDataLayout();
  info->name = "joint";
  for (const KernelInfo* k : spec.infos) info->name += "_" + k->name;
  if (info->name.size() > 200) info->name.resize(200);
  info->params.clear();
  for (size_t i = 0; i < parts.size(); i++) {
    for (ParamInfo p : spec.infos[i]->params) {
      p.offset += spec.param_offset(i);
      info->params.push_back(p);
    }
    info->contracted |= spec.infos[i]->contracted;
  }
  info->param_bytes = spec.param_bytes();
  info->ftz = spec.infos[0]->ftz;

  Function* joint = Function::Create(parts[0]->getFunctionType(), GlobalValue::ExternalLinkage, info->name, m);
  joint->setAttributes(parts[0]->getAttributes());
  info->name = joint->getName().str();       // LLVM renames it if the name is taken
  IRBuilder<> b(BasicBlock::Create(ctx, "entry", joint));
  Value *params = joint->getArg(0), *shared = joint->getArg(1);
  std::vector<AllocaInst*> cells;
  for (uint32_t bytes : spec.cell_bytes) cells.push_back(b.CreateAlloca(ArrayType::get(b.getInt8Ty(), bytes), nullptr, "cell"));
  for (AllocaInst* c : cells) c->setAlignment(Align(16));
  std::vector<Value*> blocks;                // the parameter block of each part
  std::vector<CallInst*> calls;
  for (size_t i = 0; i < parts.size(); i++) {
    // An instruction even for offset 0, so that the loads of one part can be told from those of another.
    auto* at = GetElementPtrInst::Create(b.getInt8Ty(), params, {b.getInt64(spec.param_offset(i))}, "params", b.GetInsertBlock());
    blocks.push_back(at);
    calls.push_back(b.CreateCall(parts[i], {at, shared}));
  }
  b.CreateRetVoid();
  for (CallInst* call : calls) {
    InlineFunctionInfo how;
    if (const InlineResult r = InlineFunction(*call, how); !r.isSuccess()) return not_supported(std::string("cannot inline a part: ") + r.getFailureReason());
  }

  for (const JointSpec::PrivateSlot& p : spec.private_slots) {
    const Slot& slot = spec.infos[p.part]->slots[p.slot];
    SmallVector<LoadInst*, 4> loads;
    find_loads(blocks[p.part], slot.offset, slot.size, dl, &loads);
    if (loads.empty()) return not_supported("the slot of a temporary is not loaded");
    SmallPtrSet<Value*, 16> seen;
    SmallVector<Instruction*, 16> accesses;
    for (LoadInst* l : loads) if (!find_accesses(l, spec.cell_bytes[p.cell], dl, &seen, &accesses)) return not_supported("a temporary is used for more than whole cells");
    for (Instruction* a : accesses) {
      if (auto* load = dyn_cast<LoadInst>(a)) load->setOperand(load->getPointerOperandIndex(), cells[p.cell]);
      else a->setOperand(StoreInst::getPointerOperandIndex(), cells[p.cell]);
    }
  }
  return GW_OK;
}

Expected<jit::Kernel*> joint_kernel(std::span<jit::Kernel* const> parts, const JointSpec& spec) {
  return jit::Engine::get().derive_joint(parts, spec.key(), [&](Module& m, std::span<Function* const> f, KernelInfo* info) { return build_joint(m, f, spec, info); });
}

}  // namespace gw::planner
