#include "fakes.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include "jit/canon/canon.h"
#include "support/mini_jit.h"

namespace gwt {
using namespace llvm;
namespace jit = gw::jit;
using gw::ir::Intr;

std::vector<jit::Proposal> LoopBackend::propose(const gw::KernelInfo& k, const gw::analysis::KernelSummary&, const gw::GwLaunch&, std::span<const gw::Range>, uint32_t,
                                                uint32_t contract) const {
  if (!k.free_iteration_space()) return {};
  std::vector<jit::Proposal> p = proposals;
  for (jit::Proposal& q : p) q.spec.contract = contract;
  return p;
}

gw::Expected<jit::Emitted> LoopBackend::emit(jit::BackendInput in, const jit::CompileSpec& spec) const {
  if (before) {
    if (auto r = before(in, spec); !r.ok()) return r.error();
  }
  Function* kernel = in.kernel;
  LLVMContext& ctx = *in.ctx;
  Module& m = *in.module;
  jit::Emitted out;

  // Slots with a known value become constants.
  for (const jit::Guard& g : spec.guards) {
    if (!use_guards) break;
    if (g.kind == jit::Guard::NoAlias) out.traits.guards.push_back(g);
    if (g.kind != jit::Guard::SlotEquals) continue;
    const gw::Slot& s = in.info->slots[g.a];
    for (Instruction& i : make_early_inc_range(instructions(kernel))) {
      const auto l = jit::canon::fixed_load(i, *kernel);
      if (!l || l->variable || s.source != gw::Slot::Param || l->offset != s.offset || l->size != s.size || !i.getType()->isIntegerTy()) continue;
      i.replaceAllUsesWith(ConstantInt::get(i.getType(), g.value));
      out.traits.guards.push_back(g);
    }
  }

  // The kernel with its position as arguments: tid, ntid, ctaid, nctaid, three axes each.
  IRBuilder<> b(ctx);
  Type *i32 = b.getInt32Ty(), *i64 = b.getInt64Ty(), *ptr = b.getPtrTy();
  SmallVector<Type*, 16> types{ptr, ptr};
  types.append(12, i32);
  auto* body = Function::Create(FunctionType::get(b.getVoidTy(), types, false), GlobalValue::InternalLinkage, in.symbol_prefix + "thread", m);
  ValueToValueMapTy map;
  map[kernel->getArg(0)] = body->getArg(0);
  map[kernel->getArg(1)] = body->getArg(1);
  SmallVector<ReturnInst*, 1> returns;
  CloneFunctionInto(body, kernel, map, CloneFunctionChangeType::LocalChangesOnly, returns);
  for (Instruction& i : make_early_inc_range(instructions(body))) {
    const gw::ir::IntrInfo info = jit::canon::intrinsic_of(i);
    if (info.id < Intr::Tid || info.id > Intr::Nctaid) continue;
    i.replaceAllUsesWith(body->getArg(2 + 3 * (unsigned(info.id) - unsigned(Intr::Tid)) + info.axis));
    i.eraseFromParent();
  }
  kernel->eraseFromParent();

  auto* blocks = Function::Create(FunctionType::get(b.getVoidTy(), {ptr, ptr, i64, i64}, false), GlobalValue::ExternalLinkage, in.symbol_prefix + "blocks", m);
  Argument *launch = blocks->getArg(0), *begin = blocks->getArg(2), *end = blocks->getArg(3);
  auto block = [&](const char* name) { return BasicBlock::Create(ctx, name, blocks); };
  BasicBlock *entry = block("entry"), *outer = block("outer"), *inner = block("inner"), *latch = block("latch"), *done = block("done");
  b.SetInsertPoint(entry);
  auto field = [&](Type* t, unsigned offset) { return b.CreateLoad(t, b.CreatePtrAdd(launch, b.getInt64(offset))); };
  Value* params = field(ptr, 0);
  Value *grid[3], *extent[3];
  for (unsigned a = 0; a < 3; a++) {
    grid[a] = spec.grid[int(a)] ? static_cast<Value*>(b.getInt32(spec.grid[int(a)])) : field(i32, 8 + 4 * a);
    extent[a] = spec.block[int(a)] ? static_cast<Value*>(b.getInt32(spec.block[int(a)])) : field(i32, 20 + 4 * a);
  }
  Value* threads = b.CreateMul(b.CreateMul(extent[0], extent[1]), extent[2]);
  b.CreateCondBr(b.CreateICmpULT(begin, end), outer, done);
  b.SetInsertPoint(outer);
  PHINode* index = b.CreatePHI(i64, 2);
  index->addIncoming(begin, entry);
  auto position = [&](Value* linear, Value* const e[3], Value* p[3]) {
    p[0] = b.CreateURem(linear, e[0]);
    Value* rest = b.CreateUDiv(linear, e[0]);
    p[1] = b.CreateURem(rest, e[1]);
    p[2] = b.CreateUDiv(rest, e[1]);
  };
  Value *ctaid[3], *tid[3];
  position(b.CreateTrunc(index, i32), grid, ctaid);
  b.CreateBr(inner);
  b.SetInsertPoint(inner);
  PHINode* t = b.CreatePHI(i32, 2);
  t->addIncoming(b.getInt32(0), outer);
  position(t, extent, tid);
  SmallVector<Value*, 16> args{params, ConstantPointerNull::get(b.getPtrTy())};
  for (Value* const* v : {tid, extent, ctaid, grid}) args.append(v, v + 3);
  b.CreateCall(body, args);
  Value* next = b.CreateAdd(t, b.getInt32(1));
  t->addIncoming(next, inner);
  b.CreateCondBr(b.CreateICmpULT(next, threads), inner, latch);
  b.SetInsertPoint(latch);
  Value* next_block = b.CreateAdd(index, b.getInt64(1));
  index->addIncoming(next_block, latch);
  b.CreateCondBr(b.CreateICmpULT(next_block, end), outer, done);
  b.SetInsertPoint(done);
  b.CreateRetVoid();

  out.blocks = in.symbol_prefix + "blocks";
  out.traits.notes = "loop over threads";
  out.module = std::move(in.module);
  return out;
}

namespace {
class IrFrontend final : public jit::Frontend {
 public:
  explicit IrFrontend(const IrProgram& p) : program_(p) {
    for (const auto& [name, k] : program_.kernels) names_.push_back(name);
  }
  std::span<const std::string> kernels() const override { return names_; }
  std::span<const gw::ptx::GlobalVar> globals() const override { return program_.variables; }
  gw::Expected<gw::ptx::Lowered> lower(std::string_view kernel, LLVMContext& ctx, const gw::ptx::LowerOptions&) const override {
    const auto& [ir, info] = program_.kernels.at(std::string(kernel));
    return gw::ptx::Lowered{parse_ir(ir, ctx), info};
  }
  uint64_t hash() const override {
    uint64_t h = 7;
    for (const auto& [name, k] : program_.kernels) h = gw::hash_bytes(k.first.data(), k.first.size(), h);
    return h;
  }
  uint64_t function_token(std::string_view name) const override { return 0x6757ull << 48 | (gw::hash_bytes(name.data(), name.size()) >> 16); }

 private:
  IrProgram program_;
  std::vector<std::string> names_;
};
}  // namespace

IrProgram& IrProgram::kernel(std::string_view ir, gw::KernelInfo info) {
  const std::string name = info.name;
  kernels[name] = {std::string(ir), std::move(info)};
  return *this;
}
IrProgram& IrProgram::variable(gw::ptx::GlobalVar v) {
  variables.push_back(std::move(v));
  return *this;
}
std::shared_ptr<jit::Program> IrProgram::load(const jit::ProgramOptions& options) const {
  auto p = jit::make_program(std::make_shared<IrFrontend>(*this), options);
  return p.ok() ? *p : nullptr;
}

}  // namespace gwt
