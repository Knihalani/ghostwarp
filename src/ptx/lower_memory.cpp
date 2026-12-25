// Addresses, loads and stores, atomics, fences, the private stack.
//
// The address space is flat: a generic, global, constant or private address is a host address. Only shared memory has addresses of its own: an address in
// .shared space is an offset below 2^32 from the start of the block's shared memory, the generic address is %shared plus that offset.
#include "ptx/lower.h"

#include "base/kernel_ir.h"

namespace gw::ptx {

using Kind = Operand::Kind;
namespace Intrinsic = llvm::Intrinsic;

// ---- addresses ----

FunctionLowering::Value* FunctionLowering::shared_offset(const Variable& v) {
  m_.info.uses_shared = true;
  llvm::Type* const i32 = b_.getInt32Ty();
  if (v.is_unsized) return b_.CreateCall(m_.callee("gw.dynshared", i32, {}, Effect::Pure));
  return b_.getInt32(m_.view.shared_offsets.at(&v));
}

// The memory of a variable, except of a shared one.
FunctionLowering::Value* FunctionLowering::variable_pointer(const Variable& v) {
  if (v.type == Type::None) fail_unsupported(*inst_, "texture, sampler or surface " + v.name);
  if (v.space == Space::Global || v.space == Space::Const) return m_.variable(v);
  Value*& p = var_pointers_[&v];
  if (p) return p;
  for (size_t i = 0; f_.is_entry && i < f_.params.size(); i++) {
    if (f_.params[i].var != &v) continue;
    llvm::IRBuilder<> at(allocas_end_);
    return p = at.CreateConstGEP1_64(at.getInt8Ty(), out_->getArg(0), m_.view.params[i].offset);
  }
  return p = entry_alloca(llvm::ArrayType::get(b_.getInt8Ty(), std::max<uint64_t>(v.size, 1)), v.align);
}

// `var`, `var + 4` or `var[%r1 + 4]` as the value of a register.
FunctionLowering::Value* FunctionLowering::address_of(const Operand& o, Type type) {
  const Variable& v = resolve(o.var);
  llvm::Type* const t = int_type(bits(type));
  Value* a;
  if (v.space == Space::Shared) {
    a = resize(shared_offset(v), bits(type), false);
  } else {
    if (bits(type) != 64) fail_invalid(*inst_, "the address of " + v.name + " needs 64 bits");
    a = b_.CreatePtrToInt(variable_pointer(v), t);
  }
  if (o.reg >= 0) a = b_.CreateAdd(a, b_.CreateMul(resize(read_register(o.reg, bit_type(bits(f_.regs[size_t(o.reg)]))), bits(type), false),
                                                   constant(t, o.scale)));
  return convert_bits(o.imm ? b_.CreateAdd(a, constant(t, o.imm)) : a, ir(type));
}

// The host pointer behind a memory operand.
FunctionLowering::Value* FunctionLowering::pointer(const Operand& o, Space space) {
  const Variable* const v = o.var ? &resolve(o.var) : nullptr;
  const bool is_shared = v ? v->space == Space::Shared : space == Space::Shared;
  llvm::Type* const i8 = b_.getInt8Ty();

  // The part that does not come from a variable. 32-bit addresses wrap around at 32 bits: [%r1 + 8] with %r1 = -4 is 4.
  const unsigned address_bits = o.reg >= 0 ? bits(f_.regs[size_t(o.reg)]) : is_shared ? 32 : 64;
  if (address_bits < 32) fail_invalid(*inst_, "an address needs 32 or 64 bits");
  Value* offset = constant(int_type(address_bits), o.imm);
  if (o.reg >= 0) {
    offset = read_register(o.reg, bit_type(address_bits));
    if (o.scale != 1) offset = b_.CreateMul(offset, constant(offset->getType(), o.scale));
    if (o.imm) offset = b_.CreateAdd(offset, constant(offset->getType(), o.imm));
  }
  if (is_shared) {
    m_.info.uses_shared = true;
    if (v) offset = o.reg < 0 && !o.imm ? shared_offset(*v) : b_.CreateAdd(resize(shared_offset(*v), address_bits, false), offset);
    return b_.CreateGEP(i8, shared_, resize(offset, 64, false));
  }
  if (!v) return b_.CreateIntToPtr(resize(offset, 64, false), b_.getPtrTy());
  Value* const base = variable_pointer(*v);
  return o.reg < 0 && !o.imm ? base : b_.CreateGEP(i8, base, resize(offset, 64, true));
}

// Shared memory is the only state space with addresses of its own; everywhere else cvta copies.
void FunctionLowering::convert_address(const Inst& inst) {
  if (inst.space() != Space::Shared) return result(source(1));
  m_.info.uses_shared = true;
  Value* const base = b_.CreatePtrToInt(shared_, b_.getInt64Ty());
  Value* const a = read(inst.ops[1], inst.has(Mod::To) ? Type::U64 : inst.type);
  Value* const r = inst.has(Mod::To) ? b_.CreateSub(a, base) : b_.CreateAdd(base, resize(a, 64, false));
  if (!inst.has(Mod::To) && bits(inst.type) != 64) fail_invalid(inst, "a generic address needs 64 bits");
  result(resize(r, bits(inst.type), false));
}

void FunctionLowering::is_in_space(const Inst& inst) {
  const Space space = inst.space();
  if (space == Space::Const || space == Space::Param) return result(b_.getFalse());  // there is no window for them: they look global
  const std::string name = "gw.isspace." + std::string(ptx::name(space));
  result(b_.CreateCall(m_.callee(name, int_type(1), {b_.getInt64Ty()}, Effect::Pure), {source(1)}));
}

// ---- loads and stores ----

namespace {

bool is_volatile(const Inst& inst) {
  // Synchronising accesses are volatile accesses next to a fence: every other thread runs the same code, and none may be delayed for ever.
  return inst.has(Mod::Volatile) || inst.has(Mod::Relaxed) || inst.has(Mod::Acquire) || inst.has(Mod::Release);
}

}  // namespace

void FunctionLowering::fence(llvm::AtomicOrdering order, bool block) { b_.CreateFence(order, m_.scope(block)); }

void FunctionLowering::load(const Inst& inst) {
  const Operand& to = inst.ops[0];
  const Space space = inst.space();
  const Variable* const v = inst.ops[1].var ? &resolve(inst.ops[1].var) : nullptr;
  if (inst.vec > 1 && to.elems.size() != inst.vec) fail_invalid(inst, "the vector has the wrong number of elements");
  if (inst.vec == 1 && to.is(Kind::Vector)) fail_invalid(inst, "a vector register needs .v2 or .v4");
  const bool is_constant = space == Space::Const || (v && v->space == Space::Const);

  Value* const base = pointer(inst.ops[1], space);
  const unsigned size = bytes(inst.type);
  std::vector<Value*> values;
  for (unsigned i = 0; i < inst.vec; i++) {
    const Operand& dest = inst.vec > 1 ? to.elems[i] : to;
    llvm::LoadInst* const l = b_.CreateAlignedLoad(memory_type(inst.type, dest), i ? b_.CreateConstGEP1_64(b_.getInt8Ty(), base, i * size) : base,
                                                   llvm::Align(size), is_volatile(inst));
    if (is_constant) {
      llvm::MDNode* const nothing = llvm::MDNode::get(m_.context, {});
      l->setMetadata(llvm::LLVMContext::MD_invariant_load, nothing);
      l->setMetadata(ir::kConstMD, nothing);
    }
    values.push_back(l);
  }
  if (inst.has(Mod::Acquire)) fence(llvm::AtomicOrdering::Acquire, inst.block_scope());
  // All elements are read before any register is written: the address may be one of them.
  for (unsigned i = 0; i < inst.vec; i++) write(inst.vec > 1 ? to.elems[i] : to, values[i], inst.type);
}

// The IR type of a loaded or stored value: what the register holds, if the instruction leaves it open.
llvm::Type* FunctionLowering::memory_type(Type type, const Operand& o) {
  if (is_float(type) || !o.is(Kind::Reg)) return ir(type);
  llvm::Type* const held = slot(o.reg)->getAllocatedType();
  return held->isFloatingPointTy() && held->getPrimitiveSizeInBits() == bits(type) ? held : ir(type);
}

void FunctionLowering::store(const Inst& inst) {
  const Operand& from = inst.ops[1];
  if (inst.vec > 1 && from.elems.size() != inst.vec) fail_invalid(inst, "the vector has the wrong number of elements");
  if (inst.space() == Space::Const) fail_invalid(inst, "constant memory cannot be written");
  std::vector<Value*> values;
  for (unsigned i = 0; i < inst.vec; i++) {
    const Operand& o = inst.vec > 1 ? from.elems[i] : from;
    values.push_back(convert_bits(read(o, inst.type), memory_type(inst.type, o)));
  }
  Value* const base = pointer(inst.ops[0], inst.space());
  if (inst.has(Mod::Release)) fence(llvm::AtomicOrdering::Release, inst.block_scope());
  const unsigned size = bytes(inst.type);
  for (unsigned i = 0; i < inst.vec; i++) {
    b_.CreateAlignedStore(values[i], i ? b_.CreateConstGEP1_64(b_.getInt8Ty(), base, i * size) : base, llvm::Align(size), is_volatile(inst));
  }
}

// ---- atomics ----

namespace {

llvm::AtomicOrdering ordering(Order o) {
  switch (o) {
    case Order::Relaxed: return llvm::AtomicOrdering::Monotonic;
    case Order::Acquire: return llvm::AtomicOrdering::Acquire;
    case Order::Release: return llvm::AtomicOrdering::Release;
    case Order::AcquireRelease: return llvm::AtomicOrdering::AcquireRelease;
    case Order::SequentiallyConsistent: break;
  }
  return llvm::AtomicOrdering::SequentiallyConsistent;
}

}  // namespace

// atom.add.f32 on global memory flushes subnormal numbers on a GPU. It does not here: more precise, and an atomicrmw instead of a loop.
void FunctionLowering::atomic(const Inst& inst) {
  using Rmw = llvm::AtomicRMWInst;
  const bool has_result = inst.op == Op::Atom;
  const size_t first = has_result ? 1 : 0;  // d, [a], b, c  or  [a], b
  const Type t = inst.type;
  const AtomicOp op = inst.atomic();
  const bool is_swap = op == AtomicOp::CompareSwap;
  if (inst.ops.size() < first + (is_swap ? 3 : 2)) fail_invalid(inst, "an operand is missing");

  const Operand& address = inst.ops[first];
  const bool is_shared = inst.space() == Space::Shared || (address.var && resolve(address.var).space == Space::Shared);
  const llvm::SyncScope::ID scope = m_.scope(is_shared || inst.block_scope());
  const llvm::Align align(bytes(t));
  if (!is_shared) m_.info.uses_atomics = true;
  if (!is_shared && ((has_result && !inst.ops[0].is(Kind::None)) || is_float(t))) m_.info.uses_ordered_atomics = true;

  Value* const value = source(first + 1);
  Value* const p = pointer(address, inst.space());
  Value* old;
  if (is_swap) {
    if (is_float(t)) fail_unsupported(inst);
    old = b_.CreateExtractValue(b_.CreateAtomicCmpXchg(p, value, source(first + 2), align, ordering(inst.order()), llvm::AtomicOrdering::Monotonic, scope), 0);
  } else {
    const bool number = is_float(t), sign = is_signed(t);
    Rmw::BinOp rmw = Rmw::BAD_BINOP;
    switch (op) {
      case AtomicOp::Add: rmw = number ? Rmw::FAdd : Rmw::Add; break;
      case AtomicOp::Min: rmw = number ? Rmw::FMin : sign ? Rmw::Min : Rmw::UMin; break;
      case AtomicOp::Max: rmw = number ? Rmw::FMax : sign ? Rmw::Max : Rmw::UMax; break;
      case AtomicOp::Exchange: rmw = Rmw::Xchg; break;
      case AtomicOp::And: rmw = Rmw::And; break;
      case AtomicOp::Or: rmw = Rmw::Or; break;
      case AtomicOp::Xor: rmw = Rmw::Xor; break;
      case AtomicOp::Inc: rmw = Rmw::UIncWrap; break;
      case AtomicOp::Dec: rmw = Rmw::UDecWrap; break;
      case AtomicOp::CompareSwap: break;
    }
    if (number && op != AtomicOp::Add && op != AtomicOp::Min && op != AtomicOp::Max && op != AtomicOp::Exchange) fail_unsupported(inst);
    old = b_.CreateAtomicRMW(rmw, p, value, align, ordering(inst.order()), scope);
  }
  if (has_result) result(old);
}

// ---- stack ----

void FunctionLowering::stack(const Inst& inst) {
  switch (inst.op) {
    case Op::StackSave: {
      Value* const p = b_.CreateIntrinsic(Intrinsic::stacksave, {b_.getPtrTy()}, {});
      return result(b_.CreateTrunc(b_.CreatePtrToInt(p, b_.getInt64Ty()), ir(inst.type)));
    }
    case Op::StackRestore:
      if (bits(inst.type) != 64) fail_unsupported(inst);
      b_.CreateIntrinsic(Intrinsic::stackrestore, {b_.getPtrTy()}, {b_.CreateIntToPtr(source(0), b_.getPtrTy())});
      return;
    default: {
      const int64_t align = inst.ops.size() > 2 ? inst.ops[2].imm : 8;
      if (bits(inst.type) != 64 || align <= 0 || (align & (align - 1))) fail_unsupported(inst);
      llvm::AllocaInst* const a = b_.CreateAlloca(b_.getInt8Ty(), source(1));
      a->setAlignment(llvm::Align(uint64_t(align)));
      return result(b_.CreatePtrToInt(a, b_.getInt64Ty()));
    }
  }
}

}  // namespace gw::ptx
