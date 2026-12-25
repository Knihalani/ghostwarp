// Barriers and warp operations: one call of a gw.* function each. Their full semantics (member masks, clamping of lanes, divergence) are those of
// base/kernel_ir.h; nothing is simplified here.
#include "ptx/lower.h"

namespace gw::ptx {

using Kind = Operand::Kind;

void FunctionLowering::barrier(const Inst& inst) {
  llvm::Type* const i1 = b_.getInt1Ty();
  llvm::Type* const i32 = b_.getInt32Ty();
  llvm::Type* const pointer = b_.getPtrTy();
  if (inst.op == Op::BarWarpSync) {
    m_.info.uses_warp_ops = true;
    b_.CreateCall(m_.callee("gw.warp.sync", b_.getVoidTy(), {i32, pointer}, Effect::Barrier), {source(0), shared_});
    return;
  }
  // bar.sync a {, b};  bar.red.op d, a {, b}, p;  The number of the barrier does not matter, all threads take part. A thread count would let several
  // barriers be open at once; nobody uses that.
  m_.info.uses_barrier = true;
  const bool reduces = inst.has(Mod::Reduce);
  if (inst.has(Mod::Arrive)) fail_unsupported(inst);
  if (inst.ops.size() != (reduces ? 3u : 1u)) fail_unsupported(inst, "a barrier with a thread count");
  if (!reduces) {
    b_.CreateCall(m_.callee("gw.barrier", b_.getVoidTy(), {pointer}, Effect::Barrier), {shared_});
    return;
  }
  const bool counts = inst.has(Mod::Popc);
  const std::string name = std::string("gw.barrier.") + (counts ? "popc" : inst.has(Mod::And) ? "and" : "or");
  if ((inst.type == Type::U32) != counts || (!counts && inst.combine() == Combine::None)) fail_invalid(inst, "malformed barrier reduction");
  result(b_.CreateCall(m_.callee(name, counts ? i32 : i1, {i1, pointer}, Effect::Barrier), {source(2), shared_}));
}

void FunctionLowering::warp_operation(const Inst& inst) {
  m_.info.uses_warp_ops = true;
  llvm::Type* const i1 = b_.getInt1Ty();
  llvm::Type* const i32 = b_.getInt32Ty();
  llvm::Type* const i64 = b_.getInt64Ty();
  llvm::Type* const value_and_flag = llvm::StructType::get(i32, i1);
  const auto call = [&](const std::string& name, llvm::Type* r, llvm::ArrayRef<llvm::Type*> types, llvm::ArrayRef<Value*> args) {
    return b_.CreateCall(m_.callee("gw." + name, r, types, Effect::Cross), args);
  };
  const auto pair = [&](Value* v) {
    result(b_.CreateExtractValue(v, 0));
    if (inst.dest2 >= 0) write_register(inst.dest2, b_.CreateExtractValue(v, 1), Type::Pred);
  };
  // Without .sync all lanes that are active take part.
  const bool sync = inst.has(Mod::Sync);
  const size_t mask_at = inst.op == Op::Shfl ? 4 : 2;
  if (inst.op != Op::Activemask && inst.ops.size() != mask_at + (sync ? 1 : 0)) fail_invalid(inst, "wrong number of operands");
  Value* const mask = sync ? source(mask_at) : b_.getInt32(~0u);

  switch (inst.op) {
    case Op::Activemask: return result(call("activemask", i32, {}, {}));
    case Op::Shfl: {
      const char* const mode = inst.has(Mod::Up) ? "up" : inst.has(Mod::Down) ? "down" : inst.has(Mod::Bfly) ? "bfly" : inst.has(Mod::Idx) ? "idx" : nullptr;
      if (!mode) fail_invalid(inst, "shfl needs a mode");
      return pair(call(std::string("shfl.") + mode, value_and_flag, {i32, i32, i32, i32}, {source(1), source(2), source(3), mask}));
    }
    case Op::Vote: {
      const char* const mode = inst.has(Mod::All) ? "all" : inst.has(Mod::Any) ? "any" : inst.has(Mod::Uni) ? "uni" : inst.has(Mod::Ballot) ? "ballot" : nullptr;
      const bool ballot = inst.has(Mod::Ballot);
      if (!mode || (inst.type == Type::Pred) == ballot) fail_invalid(inst, "malformed vote");
      return result(call(std::string("vote.") + mode, ballot ? i32 : i1, {i1, i32}, {source(1), mask}));
    }
    case Op::Match:
      if (!sync || inst.has(Mod::All) == inst.has(Mod::Any)) fail_invalid(inst, "malformed match");
      return pair(call(inst.has(Mod::All) ? "match.all" : "match.any", value_and_flag, {i64, i32}, {resize(source(1), 64, false), mask}));
    default: {
      static constexpr struct { Mod mod; const char* name; } kOps[] = {
          {Mod::Add, "add"}, {Mod::Min, "min"}, {Mod::Max, "max"}, {Mod::And, "and"}, {Mod::Or, "or"}, {Mod::Xor, "xor"}};
      const char* op = nullptr;
      for (const auto& o : kOps) if (inst.has(o.mod)) op = o.name;
      if (!op || !sync) fail_invalid(inst, "malformed redux");
      if (inst.has(Mod::Abs) || inst.has(Mod::NaN)) fail_unsupported(inst);
      llvm::Type* const t = ir(inst.type);
      return result(call(std::string("redux.") + op + "." + std::string(ptx::name(inst.type)), t, {t, i32}, {source(1), mask}));
    }
  }
}

}  // namespace gw::ptx
