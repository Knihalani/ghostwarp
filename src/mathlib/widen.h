// widen.h - turns the scalar functions of the bitcode library into vector code inside another module.
#pragma once
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Module.h>

#include <memory>
#include <string>

#include "base/cpu.h"
#include "base/status.h"

namespace gw::mathlib {

// The library, loaded lazily into the context of one target module: a function is parsed when it is first needed.
class Library {
 public:
  explicit Library(llvm::LLVMContext& ctx);
  // The scalar function `name` with its body. Null if there is none.
  llvm::Function* find(llvm::StringRef name);
  const std::string& error() const { return error_; }

 private:
  std::unique_ptr<llvm::Module> module_;
  std::string error_;
};

// Widens library functions into one module, for one lane count. Lane count 1 with `scalar` emits scalar code.
class Widener {
 public:
  struct Shape {
    uint32_t lanes = 1;
    bool scalar = true;          // values are T, not <lanes x T>
    uint32_t max_bits = 256;     // widest register to use: 256 or 512
  };
  Widener(llvm::Module& target, Library& library, Isa isa, Shape shape, const llvm::AttrBuilder& function_attributes);  // attributes: of slow functions, must outlive this

  // Emits the body of `source` at the insertion point of `b`. `active`: lanes that count, null = all; the others neither trap nor enter slow paths. Returns the results:
  // one value, or one per pointer argument for functions that store their results. On failure returns false, see error().
  bool emit(llvm::IRBuilder<>& b, llvm::Function& source, llvm::ArrayRef<llvm::Value*> args, llvm::Value* active, llvm::SmallVectorImpl<llvm::Value*>* results);
  const std::string& error() const { return error_; }

  llvm::Type* widened(llvm::Type* scalar) const;

 private:
  using Values = llvm::DenseMap<const llvm::Value*, llvm::Value*>;
  llvm::Value* operand(const Values& values, llvm::Value* v);
  llvm::Value* call(llvm::IRBuilder<>& b, llvm::CallInst& c, const Values& values, llvm::Value* active);
  llvm::Value* intrinsic(llvm::IRBuilder<>& b, llvm::CallInst& c, llvm::ArrayRef<llvm::Value*> args);
  llvm::Value* slow_path(llvm::IRBuilder<>& b, llvm::CallInst& c, llvm::StringRef name, bool on_host, llvm::ArrayRef<llvm::Value*> args, llvm::Value* rare);
  llvm::Function* slow_function(llvm::Function& source);
  llvm::Value* call_host_loop(llvm::IRBuilder<>& b, llvm::StringRef name, llvm::Type* result, llvm::ArrayRef<llvm::Value*> args, llvm::Value* rare);

  // Operations of device/ops.h.
  llvm::Value* operation(llvm::IRBuilder<>& b, llvm::StringRef name, llvm::ArrayRef<llvm::Value*> args);
  llvm::Value* avx512_operation(llvm::IRBuilder<>& b, llvm::StringRef name, llvm::ArrayRef<llvm::Value*> args);
  llvm::Value* table(llvm::IRBuilder<>& b, llvm::Constant* scalar_table, llvm::Value* index, uint32_t entries, llvm::Type* element);
  llvm::Value* table_in_registers(llvm::IRBuilder<>& b, llvm::Value* table, uint32_t first, uint32_t entries, llvm::Value* index, llvm::Type* element);
  llvm::Value* table_from_memory(llvm::IRBuilder<>& b, llvm::Value* table, uint32_t entries, llvm::Value* index, llvm::Type* element);
  llvm::GlobalVariable* import_table(llvm::GlobalVariable* g);
  // Applies `f` to pieces of `lanes` lanes and joins the results.
  llvm::Value* in_pieces(llvm::IRBuilder<>& b, llvm::ArrayRef<llvm::Value*> args, uint32_t lanes, llvm::function_ref<llvm::Value*(llvm::ArrayRef<llvm::Value*>)> f);
  uint32_t register_bits(llvm::Type* element) const;       // the narrowest that holds all lanes, or the widest there is
  uint32_t lanes_per_register(llvm::Type* element) const;

  llvm::Value* fail(const llvm::Twine& why);

  llvm::Module& m_;
  Library& library_;
  Isa isa_;
  Shape shape_;
  const llvm::AttrBuilder& attributes_;
  std::string error_;
};

}  // namespace gw::mathlib
