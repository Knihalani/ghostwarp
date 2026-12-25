// Registers, operands, blocks, branches and calls.
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/MDBuilder.h>

#include "base/kernel_ir.h"
#include "ptx/link.h"
#include "ptx/lower.h"
#include "ptx/math_names.h"

namespace gw::ptx {

using Kind = Operand::Kind;

FunctionLowering::FunctionLowering(ModuleLowering& m, const Function& source, llvm::Function* target)
    : m_(m), f_(source), out_(target), b_(m.context), shared_(target->getArg(source.is_entry ? 1 : 0)) {}

void FunctionLowering::run() {
  regs_.resize(f_.regs.size());
  choose_register_types();

  // Allocas live in the first block, the code starts in the second. SROA leaves an empty first block behind if there is nothing to keep.
  auto* const entry = new_block("entry");
  b_.SetInsertPoint(entry);
  allocas_end_ = b_.CreateUnreachable();
  carry_ = entry_alloca(int_type(1));

  if (!f_.is_entry) {
    for (size_t i = 0; i < f_.rets.size() + f_.params.size(); i++) {
      const bool is_ret = i < f_.rets.size();
      const Formal& formal = is_ret ? f_.rets[i] : f_.params[i - f_.rets.size()];
      Value* const pointer = out_->getArg(unsigned(1 + i));
      if (formal.var) var_pointers_[formal.var] = pointer;
    }
  }

  find_blocks();
  auto* const start = new_block("start");
  b_.SetInsertPoint(start);
  for (size_t i = 0; !f_.is_entry && i < f_.params.size(); i++) {
    const Formal& p = f_.params[i];
    if (p.reg >= 0) write_register(p.reg, b_.CreateLoad(ir(p.type), out_->getArg(unsigned(1 + f_.rets.size() + i))), p.type);
  }
  b_.CreateBr(block_at(0));

  for (uint32_t i = 0; i < f_.code.size(); i++) {
    if (const auto it = blocks_.find(i); it != blocks_.end()) {
      if (i > 0 && !b_.GetInsertBlock()->getTerminator()) b_.CreateBr(it->second);
      b_.SetInsertPoint(it->second);
    }
    inst_ = &f_.code[i];
    lower(*inst_);
  }
  if (!b_.GetInsertBlock()->getTerminator()) b_.CreateBr(block_at(uint32_t(f_.code.size())));
  if (const auto it = blocks_.find(uint32_t(f_.code.size())); it != blocks_.end()) {
    b_.SetInsertPoint(it->second);
    return_from_function();
  }

  b_.SetInsertPoint(allocas_end_);
  b_.CreateBr(start);
  allocas_end_->eraseFromParent();
}

// ---- registers ----

llvm::AllocaInst* FunctionLowering::entry_alloca(llvm::Type* type, uint64_t align) {
  llvm::IRBuilder<> at(allocas_end_);
  auto* const a = at.CreateAlloca(type);
  if (align) a->setAlignment(llvm::Align(align));
  return a;
}

// Registers start as 0. (PTX leaves them undefined, and compilers do read registers that are only written on another path.)
llvm::AllocaInst* FunctionLowering::slot(int32_t reg) {
  llvm::AllocaInst*& s = regs_[size_t(reg)];
  if (!s) {
    s = entry_alloca(reg_types_[size_t(reg)]);
    llvm::IRBuilder<> at(allocas_end_);
    at.CreateStore(llvm::Constant::getNullValue(s->getAllocatedType()), s);
  }
  return s;
}

// A register is a number of bits. Those that only ever hold floating-point values become floating-point variables, so that no bitcasts end up in loops:
// newer compilers keep floats in .b32 registers.
void FunctionLowering::choose_register_types() {
  std::vector<Type> number(f_.regs.size(), Type::None);
  std::vector<bool> is_integer(f_.regs.size(), false);
  const auto use = [&](const Operand& o, Type t) {
    if (!o.is(Kind::Reg) || t == Type::None) return;
    const size_t r = size_t(o.reg);
    if (is_float(t) && !is_packed(t) && t != Type::BF16 && bits(t) == bits(f_.regs[r]) && (number[r] == Type::None || number[r] == t)) {
      number[r] = t;
    } else {
      is_integer[r] = true;
    }
  };
  for (const Inst& inst : f_.code) {
    if (inst.op == Op::Unsupported) continue;
    const bool moves_bits = inst.op == Op::Mov || inst.op == Op::Ld || inst.op == Op::St || inst.op == Op::Selp;
    for (size_t i = 0; i < inst.ops.size(); i++) {
      const Operand& o = inst.ops[i];
      if (o.is(Kind::Memory) && o.reg >= 0) is_integer[size_t(o.reg)] = true;
      const Type t = i == 0 && inst.writes_dest() ? dest_type(inst) : inst.op == Op::Ld ? Type::None : source_type(inst, i);
      if (moves_bits && !is_float(t) && t != Type::Pred) continue;  // .b32 and .u32 say nothing about the contents
      use(o, t);
      for (const Operand& e : o.elems) if (inst.op != Op::Call) use(e, inst.op == Op::Mov ? Type::B8 : t);
    }
  }
  reg_types_.resize(f_.regs.size());
  for (size_t r = 0; r < f_.regs.size(); r++) {
    const bool as_number = number[r] != Type::None && !is_integer[r];
    reg_types_[r] = as_number ? ir(number[r]) : f_.regs[r] == Type::Pred ? int_type(1) : int_type(bits(f_.regs[r]));
  }
}

FunctionLowering::Value* FunctionLowering::convert_bits(Value* v, llvm::Type* to) {
  if (v->getType() == to) return v;
  // look through a cast in the other direction
  if (auto* cast = llvm::dyn_cast<llvm::BitCastInst>(v); cast && cast->getSrcTy() == to) return cast->getOperand(0);
  return b_.CreateBitCast(v, to);
}

FunctionLowering::Value* FunctionLowering::read_register(int32_t reg, Type type) {
  const Type declared = f_.regs[size_t(reg)];
  Value* v = b_.CreateLoad(slot(reg)->getAllocatedType(), slot(reg));
  if ((declared == Type::Pred) != (type == Type::Pred)) fail_invalid(*inst_, "a predicate and a number cannot be mixed");
  if (type == Type::Pred) return v;
  const unsigned have = bits(declared), want = bits(type);
  // Conversions, loads and stores may use a register that is wider than the type. A narrower one is extended.
  if (have != want) v = resize(convert_bits(v, int_type(have)), want, is_signed(type));
  return convert_bits(v, ir(type));
}

void FunctionLowering::write_register(int32_t reg, Value* v, Type type) {
  const Type declared = f_.regs[size_t(reg)];
  if ((declared == Type::Pred) != (type == Type::Pred)) fail_invalid(*inst_, "a predicate and a number cannot be mixed");
  llvm::AllocaInst* const s = slot(reg);
  if (type != Type::Pred) {
    const unsigned have = bits(type), want = bits(declared);
    if (have > want) fail_invalid(*inst_, "the result does not fit into its register");
    if (have != want) v = resize(convert_bits(v, int_type(have)), want, is_signed(type));
    v = convert_bits(v, s->getAllocatedType());
  }
  if (select_) v = b_.CreateSelect(select_, v, b_.CreateLoad(s->getAllocatedType(), s));
  b_.CreateStore(v, s);
}

void FunctionLowering::write(const Operand& dest, Value* v, Type type) {
  if (dest.is(Kind::None)) return;
  if (!dest.is(Kind::Reg)) fail_invalid(*inst_, "the result needs a register");
  write_register(dest.reg, v, type);
}

// ---- operands ----

FunctionLowering::Value* FunctionLowering::read(const Operand& o, Type type) {
  switch (o.kind) {
    case Kind::Reg: {
      Value* const v = read_register(o.reg, type);
      return o.negated ? b_.CreateNot(v) : v;
    }
    case Kind::Int: case Kind::Float32: case Kind::Float64: return literal(o, type);
    case Kind::Special: {
      if ((o.special.type == Type::Pred) != (type == Type::Pred)) fail_invalid(*inst_, "a predicate and a number cannot be mixed");
      Value* const v = special(o.special);
      return type == Type::Pred ? v : convert_bits(resize(v, bits(type), false), ir(type));
    }
    case Kind::VarAddress: return address_of(o, type);
    case Kind::FuncAddress:
      if (bits(type) != 64 || is_float(type)) fail_invalid(*inst_, "the address of a function needs 64 bits");
      return constant(int_type(64), int64_t(function_token(resolve(o.func).name)));
    default: fail_invalid(*inst_, "malformed operand");
  }
}

FunctionLowering::Value* FunctionLowering::literal(const Operand& o, Type type) {
  if (o.is(Kind::Int)) {
    if (type == Type::Pred) return b_.getInt1(o.imm != 0);
    if (type == Type::F32 || type == Type::F64) {
      if (o.imm) fail_invalid(*inst_, "a floating-point operand needs a floating-point literal");
      return llvm::ConstantFP::get(ir(type), 0.0);
    }
    return convert_bits(llvm::ConstantInt::get(int_type(bits(type)), llvm::APInt(64, uint64_t(o.imm)).sextOrTrunc(bits(type))), ir(type));
  }
  const bool is_f32 = o.is(Kind::Float32);
  if (!is_float(type)) {             // the bits of the number
    if (bits(type) != (is_f32 ? 32 : 64)) fail_invalid(*inst_, "a floating-point literal of another size");
    return constant(ir(type), o.imm);
  }
  llvm::APFloat number(is_f32 ? llvm::APFloat::IEEEsingle() : llvm::APFloat::IEEEdouble(), llvm::APInt(is_f32 ? 32 : 64, uint64_t(o.imm)));
  const Type to = element(type);
  const llvm::fltSemantics& semantics = to == Type::F16   ? llvm::APFloat::IEEEhalf()
                                        : to == Type::BF16 ? llvm::APFloat::BFloat()
                                        : to == Type::F32  ? llvm::APFloat::IEEEsingle()
                                                           : llvm::APFloat::IEEEdouble();
  bool inexact;
  number.convert(semantics, llvm::APFloat::rmNearestTiesToEven, &inexact);
  if (is_packed(type)) fail_invalid(*inst_, "a packed operand needs a register");
  if (type == Type::BF16) return llvm::ConstantInt::get(ir(type), number.bitcastToAPInt());
  return llvm::ConstantFP::get(m_.context, number);
}

FunctionLowering::Value* FunctionLowering::special(const Special& s) {
  using K = SpecialKind;
  llvm::Type* const i32 = b_.getInt32Ty();
  llvm::Type* const i64 = b_.getInt64Ty();
  const auto position = [&](const std::string& name) { return b_.CreateCall(m_.callee("gw." + name, i32, {}, Effect::Pure)); };
  const auto axis = [&](const char* name) { return position(std::string(name) + "." + "xyz"[s.axis]); };
  const auto runtime = [&](const char* name) -> Value* {
    llvm::Function* const f = m_.callee(name, i64, {}, Effect::Runtime);
    f->setOnlyAccessesInaccessibleMemory();
    f->setWillReturn();
    return b_.CreateCall(f);
  };
  const auto low = [&](Value* v) { return b_.CreateTrunc(v, i32); };
  const auto high = [&](Value* v) { return b_.CreateTrunc(b_.CreateLShr(v, 32), i32); };
  const auto lane_bit = [&] { m_.info.uses_warp_ops = true; return b_.CreateShl(b_.getInt32(1), position("laneid")); };
  const auto shared_size = [&] { return low(b_.CreateCall(m_.callee("gw.sharedsize", i64, {}, Effect::Pure))); };
  switch (s.kind) {
    case K::Tid: return axis("tid");
    case K::Ntid: return axis("ntid");
    case K::Ctaid: return axis("ctaid");
    case K::Nctaid: return axis("nctaid");
    case K::LaneId: m_.info.uses_warp_ops = true; return position("laneid");
    case K::WarpId: m_.info.uses_warp_ops = true; return position("warpid");
    case K::NWarpId: return position("nwarpid");
    case K::GridId: return b_.CreateCall(m_.callee("gw.gridid", i64, {}, Effect::Pure));
    case K::LanemaskEq: return lane_bit();
    case K::LanemaskLt: return b_.CreateSub(lane_bit(), b_.getInt32(1));
    case K::LanemaskGe: return b_.CreateNeg(lane_bit());
    case K::LanemaskLe: { Value* const bit = lane_bit(); return b_.CreateOr(bit, b_.CreateSub(bit, b_.getInt32(1))); }
    case K::LanemaskGt: { Value* const bit = lane_bit(); return b_.CreateNot(b_.CreateOr(bit, b_.CreateSub(bit, b_.getInt32(1)))); }
    case K::Clock: return low(runtime("gw_rt_clock64"));
    case K::ClockHi: return high(runtime("gw_rt_clock64"));
    case K::Clock64: return runtime("gw_rt_clock64");
    case K::GlobalTimer: return runtime("gw_rt_globaltimer");
    case K::GlobalTimerLo: return low(runtime("gw_rt_globaltimer"));
    case K::GlobalTimerHi: return high(runtime("gw_rt_globaltimer"));
    case K::TotalShared: m_.info.uses_shared = true; return shared_size();
    case K::DynamicShared: m_.info.uses_shared = true; return b_.CreateSub(shared_size(), position("dynshared"));
    case K::Constant: return llvm::ConstantInt::get(ir(s.type), s.value);
  }
  fail_unsupported(*inst_);
}

// ---- blocks ----

llvm::BasicBlock* FunctionLowering::new_block(const char* name) { return llvm::BasicBlock::Create(m_.context, name, out_); }

llvm::BasicBlock* FunctionLowering::block_at(uint32_t index) {
  llvm::BasicBlock*& b = blocks_[index];
  if (!b) b = new_block("bb");
  return b;
}

void FunctionLowering::find_blocks() {
  block_at(0);
  for (uint32_t i = 0; i < f_.code.size(); i++) {
    const Inst& inst = f_.code[i];
    if (inst.op == Op::Bra) block_at(uint32_t(inst.ops[0].imm));
    if (inst.op == Op::Brx) {
      for (uint32_t target : f_.branch_tables[size_t(inst.ops[1].imm)]) block_at(target);
    }
    if (inst.op == Op::Bra || inst.op == Op::Brx || inst.op == Op::Ret || inst.op == Op::Exit || inst.op == Op::Trap) block_at(i + 1);
  }
}

FunctionLowering::Value* FunctionLowering::guard() {
  Value* const p = read_register(inst_->guard, Type::Pred);
  return inst_->guard_negated ? b_.CreateNot(p) : p;
}

// Instructions that only compute: a guard on them selects between the new and the old value, which keeps the control flow simple.
static bool is_pure(Op op) {
  switch (op) {
    case Op::Unsupported: case Op::Ld: case Op::St: case Op::Atom: case Op::Red: case Op::Call: case Op::Bar: case Op::BarWarpSync:
    case Op::Fence: case Op::Membar: case Op::Shfl: case Op::Vote: case Op::Match: case Op::Activemask: case Op::Redux:
    case Op::StackSave: case Op::StackRestore: case Op::Alloca: return false;
    default: return true;
  }
}

void FunctionLowering::lower(const Inst& inst) {
  if (inst.op == Op::Hint) return;
  if (terminator(inst)) return;
  if (inst.guard < 0) return computation(inst);
  if (is_pure(inst.op)) {
    select_ = guard();
    computation(inst);
    select_ = nullptr;
    return;
  }
  llvm::BasicBlock* const then = new_block("then");
  llvm::BasicBlock* const next = new_block("next");
  b_.CreateCondBr(guard(), then, next);
  b_.SetInsertPoint(then);
  computation(inst);
  if (!b_.GetInsertBlock()->getTerminator()) b_.CreateBr(next);
  b_.SetInsertPoint(next);
}

// Branches, ret, exit, trap. Returns false if the instruction is something else.
bool FunctionLowering::terminator(const Inst& inst) {
  switch (inst.op) {
    case Op::Bra: case Op::Brx: case Op::Ret: case Op::Exit: case Op::Trap: break;
    default: return false;
  }
  llvm::BasicBlock* const next = blocks_[uint32_t(inst_ - f_.code.data()) + 1];
  if (inst.op == Op::Bra) {
    llvm::BasicBlock* const target = block_at(uint32_t(inst.ops[0].imm));
    if (inst.guard < 0) {
      b_.CreateBr(target);
    } else {
      auto* const branch = b_.CreateCondBr(guard(), target, next);
      if (inst.has(Mod::Uni)) branch->setMetadata(ir::kUniformMD, llvm::MDNode::get(m_.context, {}));
    }
    return true;
  }
  if (inst.guard >= 0) {
    llvm::BasicBlock* const taken = new_block("then");
    b_.CreateCondBr(guard(), taken, next);
    b_.SetInsertPoint(taken);
  }
  switch (inst.op) {
    case Op::Brx: branch_table(inst); break;
    case Op::Ret: return_from_function(); break;
    case Op::Exit:
      if (f_.is_entry) {
        b_.CreateRetVoid();
      } else {
        llvm::Function* const exit = m_.callee("gw.exit", b_.getVoidTy(), {}, Effect::Runtime);
        exit->setDoesNotReturn();
        b_.CreateCall(exit);
        b_.CreateUnreachable();
      }
      break;
    default: unreachable_trap(); break;
  }
  return true;
}

void FunctionLowering::unreachable_trap() {
  llvm::Function* const trap = m_.callee("gw.trap", b_.getVoidTy(), {}, Effect::Runtime);
  trap->setDoesNotReturn();
  b_.CreateCall(trap);
  b_.CreateUnreachable();
}

// brx.idx: an index beyond the table is undefined behaviour in PTX; here it ends the launch.
void FunctionLowering::branch_table(const Inst& inst) {
  const std::vector<uint32_t>& table = f_.branch_tables[size_t(inst.ops[1].imm)];
  llvm::BasicBlock* const bad = new_block("bad_index");
  auto* const sw = b_.CreateSwitch(source(0), bad, unsigned(table.size()));
  for (size_t i = 0; i < table.size(); i++) sw->addCase(b_.getInt32(uint32_t(i)), block_at(table[i]));
  b_.SetInsertPoint(bad);
  unreachable_trap();
}

void FunctionLowering::return_from_function() {
  for (size_t i = 0; !f_.is_entry && i < f_.rets.size(); i++) {
    const Formal& r = f_.rets[i];
    if (r.reg >= 0) b_.CreateStore(read_register(r.reg, r.type), out_->getArg(unsigned(1 + i)));
  }
  b_.CreateRetVoid();
}

void FunctionLowering::computation(const Inst& inst) {
  switch (inst.op) {
    case Op::Add: case Op::Sub: case Op::Mul: case Op::Min: case Op::Max: case Op::Abs: case Op::Neg:
      return is_float(inst.type) ? arithmetic(inst) : integer(inst);
    case Op::Mad: return is_float(inst.type) ? arithmetic(inst) : multiply_add(inst);
    case Op::Div: case Op::Rem: return is_float(inst.type) ? arithmetic(inst) : divide(inst);
    case Op::Fma: case Op::Rcp: case Op::Sqrt: case Op::Rsqrt: case Op::Sin: case Op::Cos: case Op::Lg2: case Op::Ex2: case Op::Tanh:
    case Op::Copysign: return arithmetic(inst);
    case Op::Mul24: case Op::Mad24: return multiply_add(inst);
    case Op::Sad: return integer(inst);
    case Op::Addc: case Op::Subc: case Op::Madc: return carry_arithmetic(inst);
    case Op::Popc: case Op::Clz: case Op::Bfind: case Op::Brev: return count_bits(inst);
    case Op::Fns: return find_nth_set(inst);
    case Op::Bfe: case Op::Bfi: case Op::Bmsk: case Op::Szext: return bit_field(inst);
    case Op::Dp4a: case Op::Dp2a: return dot_product(inst);
    case Op::Clmad: return carryless_multiply(inst);
    case Op::Video: return video(inst);
    case Op::Testp: return class_test(inst);
    case Op::Set: case Op::Setp: return compare(inst);
    case Op::Selp: case Op::Slct: return select(inst);
    case Op::And: case Op::Or: case Op::Xor: case Op::Not: case Op::Cnot: case Op::Shl: case Op::Shr: return logic(inst);
    case Op::Lop3: return lut(inst);
    case Op::Shf: return funnel_shift(inst);
    case Op::Prmt: return permute_bytes(inst);
    case Op::Mov: return move(inst);
    case Op::Ld: return load(inst);
    case Op::St: return store(inst);
    case Op::Isspacep: return is_in_space(inst);
    case Op::Cvta: return convert_address(inst);
    case Op::Cvt: return convert(inst);
    case Op::Call: return call(inst);
    case Op::Atom: case Op::Red: return atomic(inst);
    case Op::Fence: return fence(inst.order() == Order::SequentiallyConsistent ? llvm::AtomicOrdering::SequentiallyConsistent
                                                                               : llvm::AtomicOrdering::AcquireRelease, inst.block_scope());
    case Op::Membar: return fence(llvm::AtomicOrdering::SequentiallyConsistent, inst.block_scope());
    case Op::Bar: case Op::BarWarpSync: return barrier(inst);
    case Op::Shfl: case Op::Vote: case Op::Match: case Op::Activemask: case Op::Redux: return warp_operation(inst);
    case Op::StackSave: case Op::StackRestore: case Op::Alloca: return stack(inst);
    default: fail_unsupported(inst);
  }
}

// ---- calls ----

// Where the callee finds an argument or leaves a result: the .param variable named in the call, or, in the old style with registers and
// literals, a temporary.
FunctionLowering::Value* FunctionLowering::argument_slot(const Operand& o, Type type, bool is_input) {
  if (o.is(Kind::VarAddress) && resolve(o.var).space == Space::Param && o.reg < 0) {
    Value* const p = variable_pointer(resolve(o.var));
    return o.imm ? b_.CreateConstGEP1_64(b_.getInt8Ty(), p, uint64_t(o.imm)) : p;
  }
  Value* const temporary = entry_alloca(ir(type));
  if (is_input) b_.CreateStore(read(o, type), temporary);
  return temporary;
}

void FunctionLowering::call(const Inst& inst) {
  const std::vector<Operand>& rets = inst.ops[0].elems;
  const std::vector<Operand>& args = inst.ops[2].elems;
  const Function* const callee = inst.ops[1].is(Kind::FuncAddress) ? &resolve(inst.ops[1].func) : nullptr;
  const Prototype* const prototype = inst.ops.size() > 3 ? &f_.prototypes[size_t(inst.ops[3].imm)] : nullptr;
  if (!callee && !prototype) fail_unsupported(inst, "indirect call without a prototype");
  const std::vector<Formal>& formal_rets = callee ? callee->rets : prototype->rets;
  const std::vector<Formal>& formal_params = callee ? callee->params : prototype->params;
  if (rets.size() != formal_rets.size() || args.size() != formal_params.size()) fail_invalid(inst, "the call does not match the function");

  std::vector<Value*> ret_slots, arg_slots;
  for (size_t i = 0; i < rets.size(); i++) ret_slots.push_back(argument_slot(rets[i], formal_rets[i].type, false));
  for (size_t i = 0; i < args.size(); i++) arg_slots.push_back(argument_slot(args[i], formal_params[i].type, true));

  if (!callee) call_indirect(inst, ret_slots, arg_slots);
  else if (callee->is_extern) call_extern(*callee, ret_slots, arg_slots);
  else call_direct(*callee, ret_slots, arg_slots);

  for (size_t i = 0; i < rets.size(); i++) {
    if (!rets[i].is(Kind::Reg)) continue;
    write(rets[i], b_.CreateLoad(ir(formal_rets[i].type), ret_slots[i]), formal_rets[i].type);
  }
}

void FunctionLowering::call_direct(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args) {
  if (f.is_entry) fail_unsupported(*inst_, "a kernel cannot be called");
  std::vector<Value*> all{shared_};
  all.insert(all.end(), rets.begin(), rets.end());
  all.insert(all.end(), args.begin(), args.end());
  b_.CreateCall(m_.function(f), all);
}

// The value in the register is a token. Every function it can stand for gets a direct call.
void FunctionLowering::call_indirect(const Inst& inst, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args) {
  const std::vector<const Function*> targets = m_.view.targets(f_.prototypes[size_t(inst.ops[3].imm)]);
  llvm::BasicBlock* const bad = new_block("no_such_function");
  llvm::BasicBlock* const done = new_block("called");
  auto* const sw = b_.CreateSwitch(read(inst.ops[1], Type::U64), bad, unsigned(targets.size()));
  for (const Function* f : targets) {
    llvm::BasicBlock* const block = new_block("call");
    sw->addCase(b_.getInt64(function_token(f->name)), block);
    b_.SetInsertPoint(block);
    call_direct(*f, rets, args);
    b_.CreateBr(done);
  }
  b_.SetInsertPoint(bad);
  unreachable_trap();
  b_.SetInsertPoint(done);
}

// Runtime and math functions take their arguments by value.
void FunctionLowering::call_extern(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args) {
  llvm::Type* const pointer = b_.getPtrTy();
  llvm::Type* const i32 = b_.getInt32Ty();
  llvm::Type* const i64 = b_.getInt64Ty();
  const auto expect = [&](size_t n_rets, size_t n_args) {
    if (rets.size() < n_rets || args.size() < n_args) fail_invalid(*inst_, "unexpected declaration of " + f.name);
  };
  const auto arg = [&](size_t i, llvm::Type* t) { return b_.CreateLoad(t, args[i]); };
  switch (builtin(f.name)) {
    case Builtin::Vprintf: {
      expect(1, 2);
      m_.info.host_visible_effects = true;
      llvm::Function* const g = m_.callee("gw_rt_vprintf", i32, {pointer, pointer}, Effect::Runtime);
      b_.CreateStore(b_.CreateCall(g, {arg(0, pointer), arg(1, pointer)}), rets[0]);
      return;
    }
    case Builtin::Malloc: {
      expect(1, 1);
      m_.info.host_visible_effects = true;
      Value* const size = f.params[0].size == 4 ? b_.CreateZExt(arg(0, i32), i64) : arg(0, i64);
      Value* const p = b_.CreateCall(m_.callee("gw_rt_malloc", pointer, {i64}, Effect::Runtime), {size});
      b_.CreateStore(b_.CreatePtrToInt(p, i64), rets[0]);
      return;
    }
    case Builtin::Free:
      expect(0, 1);
      m_.info.host_visible_effects = true;
      b_.CreateCall(m_.callee("gw_rt_free", b_.getVoidTy(), {pointer}, Effect::Runtime), {arg(0, pointer)});
      return;
    case Builtin::AssertFail: {
      expect(0, 4);
      m_.info.host_visible_effects = true;
      llvm::Function* const g = m_.callee("gw_rt_assert", b_.getVoidTy(), {pointer, pointer, i32, pointer}, Effect::Runtime);
      g->setDoesNotReturn();
      b_.CreateCall(g, {arg(0, pointer), arg(1, pointer), arg(2, i32), arg(3, pointer)});
      b_.CreateUnreachable();
      b_.SetInsertPoint(new_block("after_assert"));
      return;
    }
    case Builtin::PureVirtual:
      unreachable_trap();
      b_.SetInsertPoint(new_block("after_pure_virtual"));
      return;
    case Builtin::Math: return call_math(f, rets, args);
    case Builtin::None: fail_unsupported(*inst_, "call of the undefined function " + f.name);
  }
}

void FunctionLowering::call_math(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args) {
  const std::optional<MathSignature> s = math_signature(f.name, unsigned(args.size()), !rets.empty());
  if (!s) fail_unsupported(*inst_, "unknown math function " + f.name);
  std::vector<llvm::Type*> types;
  std::vector<Value*> values;
  for (size_t i = 0; i < s->args.size(); i++) {
    if (f.params[i].size != bytes(s->args[i])) fail_invalid(*inst_, "unexpected declaration of " + f.name);
    types.push_back(ir(s->args[i]));
    values.push_back(b_.CreateLoad(types.back(), args[i]));
  }
  if (!s->has_pair) {
    if (f.rets[0].size != bytes(s->result)) fail_invalid(*inst_, "unexpected declaration of " + f.name);
    b_.CreateStore(b_.CreateCall(m_.callee(f.name, ir(s->result), types, Effect::Pure), values), rets[0]);
    return;
  }
  // sincos: the results are returned together, PTX wants them behind two pointers.
  llvm::Type* const t = ir(s->result);
  Value* const pair = b_.CreateCall(m_.callee(f.name, llvm::StructType::get(t, t), types, Effect::Pure), values);
  for (unsigned i = 0; i < 2; i++) {
    b_.CreateStore(b_.CreateExtractValue(pair, i), b_.CreateLoad(b_.getPtrTy(), args[s->args.size() + i]));
  }
}

}  // namespace gw::ptx
