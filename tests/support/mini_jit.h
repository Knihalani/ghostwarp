// mini_jit.h - run LLVM IR in a unit test without the engine. FROZEN CONTRACT.
#pragma once
#include <memory>
#include <string_view>

namespace llvm { class LLVMContext; class Module; class TargetMachine; }

namespace gwt {

struct Symbol { const char* name; const void* address; };  // module variables and runtime functions that the IR refers to

// Parses textual IR and sets the host triple and data layout. Aborts with a message on a syntax error.
std::unique_ptr<llvm::Module> parse_ir(std::string_view text, llvm::LLVMContext& ctx);
// Host target machine at -O2.
std::unique_ptr<llvm::TargetMachine> host_machine();

class MiniJit {
 public:
  MiniJit();
  ~MiniJit();
  void define(const char* name, const void* address);                                       // before add()
  void add(std::unique_ptr<llvm::Module> m, std::unique_ptr<llvm::LLVMContext> ctx, bool optimise = true);  // -O2 pipeline, then codegen
  void* lookup(const char* name);                                                           // null if missing; prints the reason
  template <class F> F fn(const char* name) { return reinterpret_cast<F>(lookup(name)); }

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace gwt
