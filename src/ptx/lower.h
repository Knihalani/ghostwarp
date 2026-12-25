// lower.h - PTX to scalar LLVM IR, the inside. Private to src/ptx.
//
// ModuleLowering holds what the functions of one kernel share: the module, declarations, the kernel's facts. FunctionLowering
// translates one function. Its member functions are spread over
//   lower_function.cpp   registers, operands, blocks, branches, calls
//   lower_integer.cpp    integer, logic, comparison and selection
//   lower_float.cpp      floating point and conversions
//   lower_video.cpp      video instructions
//   lower_memory.cpp     addresses, loads, stores, atomics, fences
//   lower_sync.cpp       barriers and warp operations
// Registers become allocas; SROA turns them into SSA values afterwards.
#pragma once
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "ptx/ast.h"
#include "ptx/frontend.h"
#include "ptx/kernel_view.h"

namespace gw::ptx {

enum class Effect : uint8_t {
  Pure,                              // memory(none), can be moved and removed
  Cross,                             // depends on what other threads of the warp do: convergent, but touches no memory
  Barrier,                           // convergent, orders memory
  Runtime,                           // a call into the runtime with effects of its own
};

class ModuleLowering {
 public:
  ModuleLowering(const KernelView& view, llvm::LLVMContext& context, const LowerOptions& options);
  Lowered run();

  // Services for FunctionLowering.
  llvm::Function* function(const Function& f);         // the definition a call refers to
  llvm::Value* variable(const Variable& v);            // a module variable in global or constant memory
  llvm::Function* callee(const std::string& name, llvm::Type* result, llvm::ArrayRef<llvm::Type*> args, Effect effect);
  llvm::Type* type(Type t);                            // how a value of this type is computed with
  llvm::SyncScope::ID scope(bool block);

  const KernelView& view;
  llvm::LLVMContext& context;
  const LowerOptions options;
  std::unique_ptr<llvm::Module> module;
  KernelInfo info;

 private:
  std::unordered_map<const Function*, llvm::Function*> functions_;
};

class FunctionLowering {
 public:
  FunctionLowering(ModuleLowering& m, const Function& source, llvm::Function* target);
  void run();

 private:
  using Value = llvm::Value;

  // --- lower_function.cpp: registers and operands
  llvm::AllocaInst* entry_alloca(llvm::Type* type, uint64_t align = 0);
  llvm::AllocaInst* slot(int32_t reg);
  void choose_register_types();
  Value* read_register(int32_t reg, Type type);
  Value* read(const Operand& o, Type type);            // type(t) of the module
  Value* source(size_t i) { return read(inst_->ops[i], source_type(*inst_, i)); }
  Value* literal(const Operand& o, Type type);
  Value* special(const Special& s);
  void write(const Operand& dest, Value* v, Type type);
  void write_register(int32_t reg, Value* v, Type type);
  void result(Value* v) { write(inst_->ops[0], v, dest_type(*inst_)); }
  Value* convert_bits(Value* v, llvm::Type* to);       // bitcast, also between pointers and integers of the same size

  // --- control flow
  void find_blocks();
  llvm::BasicBlock* block_at(uint32_t index);
  llvm::BasicBlock* new_block(const char* name);
  void lower(const Inst& inst);
  bool terminator(const Inst& inst);
  void computation(const Inst& inst);
  void branch_table(const Inst& inst);
  void return_from_function();
  void unreachable_trap();
  Value* guard();

  void call(const Inst& inst);
  void call_direct(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args);
  void call_indirect(const Inst& inst, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args);
  void call_extern(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args);
  void call_math(const Function& f, llvm::ArrayRef<Value*> rets, llvm::ArrayRef<Value*> args);
  Value* argument_slot(const Operand& o, Type type, bool is_input);

  // --- lower_integer.cpp
  void integer(const Inst& inst);                      // add ... max, sad
  void carry_arithmetic(const Inst& inst);
  void multiply_add(const Inst& inst);
  void divide(const Inst& inst);
  void bit_field(const Inst& inst);
  void count_bits(const Inst& inst);
  void find_nth_set(const Inst& inst);
  void dot_product(const Inst& inst);
  void carryless_multiply(const Inst& inst);
  void permute_bytes(const Inst& inst);
  void logic(const Inst& inst);
  void lut(const Inst& inst);
  void funnel_shift(const Inst& inst);
  Value* integer_operation(const Inst& inst, Type type, Value* a, Value* b);
  void set_carry(Value* carry);
  Value* product_half(const Inst& inst);
  Value* in_range_amount(Value* amount, unsigned bits);
  void compare(const Inst& inst);
  void select(const Inst& inst);
  void move(const Inst& inst);
  Value* comparison(Compare op, Type type, Value* a, Value* b);
  Value* combine(Combine op, Value* a, Value* b);
  Value* shift_left(Value* v, Value* amount);          // amounts beyond the width shift everything out
  Value* shift_right(Value* v, Value* amount, bool arithmetic);
  Value* resize(Value* v, unsigned bits, bool is_signed);

  // --- lower_float.cpp
  void arithmetic(const Inst& inst);                   // add sub mul fma div sqrt rcp ..., elementwise for packed types
  Value* float_operation(const Inst& inst, Type type, llvm::ArrayRef<Value*> v);
  Value* rounded(const char* op, Rounding mode, Type type, llvm::ArrayRef<Value*> v);
  Value* approximate(const char* function, Type type, Value* v);
  Value* min_max(const Inst& inst, Type type, llvm::ArrayRef<Value*> v);
  Value* half_fma(Value* a, Value* b, Value* c);
  Value* bfloat_fma(Value* a, Value* b, Value* c);
  Value* sum_to_odd(Value* a, Value* b);
  Value* high_word_reciprocal(Value* v, bool square_root);
  void class_test(const Inst& inst);
  void convert(const Inst& inst);
  Value* convert_value(const Inst& inst, Type to, Type from, Value* v);
  Value* float_to_int(const Inst& inst, Type to, Type from, Value* v);
  Value* int_to_float(const Inst& inst, Type to, Type from, Value* v);
  Value* float_to_float(const Inst& inst, Type to, Type from, Value* v);
  Value* round_to_integral(Rounding mode, Value* v);
  Value* saturate_integer(Value* v, Type from, Type to);
  Value* clamp_unit(Value* v);                         // .sat
  Value* extend(Value* v, Type from);                  // f16 and bf16 to f32, exactly
  Value* to_bfloat(Value* v, Rounding mode);           // f32 to the bits of a bf16
  Value* narrow_to_odd(Value* v);                      // f64 to f32, keeping enough information to round again
  Value* flush(Value* v);                              // subnormal f32 to a zero of the same sign
  Value* extract(Value* packed, Type type, unsigned i);
  Value* pack(llvm::ArrayRef<Value*> elements, Type type);
  bool flushes(const Inst& inst, Type type) const { return inst.has(Mod::Ftz) && type == Type::F32; }

  // --- lower_video.cpp
  void video(const Inst& inst);
  Value* video_lane(const Video& v, Value* a, Value* b);
  Value* video_multiply_add(const Video& v, Value* a, Value* b, Value* c);

  // --- lower_memory.cpp
  Value* variable_pointer(const Variable& v);
  Value* address_of(const Operand& o, Type type);      // the value of a variable's address in a register
  Value* shared_offset(const Variable& v);
  Value* pointer(const Operand& memory, Space space);
  llvm::Type* memory_type(Type type, const Operand& o);
  void load(const Inst& inst);
  void store(const Inst& inst);
  void atomic(const Inst& inst);
  void fence(llvm::AtomicOrdering order, bool block);
  void convert_address(const Inst& inst);
  void is_in_space(const Inst& inst);
  void stack(const Inst& inst);

  // --- lower_sync.cpp
  void barrier(const Inst& inst);
  void warp_operation(const Inst& inst);

  // shorthands
  llvm::Type* ir(Type t) { return m_.type(t); }
  llvm::Type* int_type(unsigned bits) { return b_.getIntNTy(bits); }
  Value* intrinsic(llvm::Intrinsic::ID id, llvm::ArrayRef<Value*> args) { return b_.CreateIntrinsic(id, {args[0]->getType()}, args); }
  Value* constant(llvm::Type* t, int64_t v) { return llvm::ConstantInt::getSigned(t, v); }
  static unsigned width(Value* v) { return v->getType()->getIntegerBitWidth(); }

  ModuleLowering& m_;
  const Function& f_;
  llvm::Function* const out_;
  llvm::IRBuilder<> b_;
  Value* const shared_;                                // %shared
  llvm::Instruction* allocas_end_ = nullptr;           // new allocas go in front of it
  std::vector<llvm::AllocaInst*> regs_;
  std::vector<llvm::Type*> reg_types_;
  llvm::AllocaInst* carry_ = nullptr;                  // CC.CF
  std::unordered_map<const Variable*, Value*> var_pointers_;
  std::map<uint32_t, llvm::BasicBlock*> blocks_;       // first instruction -> block
  const Inst* inst_ = nullptr;                         // being lowered
  Value* select_ = nullptr;                            // guard of a pure instruction: results are selected, not branched around
};

}  // namespace gw::ptx
