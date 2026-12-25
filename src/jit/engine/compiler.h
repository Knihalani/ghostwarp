// compiler.h - from host IR to machine code in memory: LLVM's x86 pipeline, object files, linking. Private to module jit.
//
// Two steps, so that object files can go to the disk cache in between: compile_object() depends on nothing but its input, load_object() binds an object to the
// addresses of this process.
#pragma once
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/cpu.h"
#include "base/status.h"

namespace llvm { class LLVMContext; class Module; class TargetMachine; }

namespace gw::jit {

struct CodeTarget {
  Isa isa = Isa::Avx2;
  bool fp16 = false, bf16 = false;
  uint8_t effort = 2;                // as in CompileSpec
  bool operator==(const CodeTarget&) const = default;
};

// A target machine of the calling thread, valid until the thread ends.
llvm::TargetMachine& target_machine(const CodeTarget& t);
void set_host_layout(llvm::Module& m);  // triple and data layout

// Makes errors that LLVM reports through the context (inline assembly, unselectable intrinsics) come back as text instead of ending the process.
// The string must outlive the uses of the context.
void collect_diagnostics(llvm::LLVMContext& ctx, std::string* text);

// Defines the math functions, optimises and generates code. flush_denormals: the code runs with FTZ and DAZ set, so constants must be folded that way.
// dump: base name of files to write for GW_DUMP, empty = none. Call it through contained().
Expected<std::string> compile_object(llvm::Module& m, const CodeTarget& target, bool flush_denormals, const std::string& dump = {});

// Machine code in memory, unmapped with the last reference.
class LoadedCode {
 public:
  virtual ~LoadedCode() = default;
  std::vector<void*> symbols;        // addresses in the order requested; null for names the object does not define
  size_t code_bytes = 0;
};
// Address of an external symbol, or null.
using Resolve = std::function<void*(std::string_view name)>;
Expected<std::shared_ptr<LoadedCode>> load_object(std::string_view object, std::span<const std::string> symbols, const Resolve& resolve);

// After load_object() crashed or was abandoned: its locks may be held for ever, so later calls use a fresh linker. Loaded code stays valid.
void abandon_session();

// Runtime functions (gw_rt_*), slow paths of the math library and the few C library functions that LLVM calls by itself. Null: generated code may not use it.
void* runtime_symbol(std::string_view name);

// Identifies compiler, CPU and engine build for the keys of the disk cache.
uint64_t toolchain_hash();

// Appends to a file in the GW_DUMP directory.
void dump_text(const std::string& name, std::string_view text);
void dump_module(const std::string& name, const llvm::Module& m);

}  // namespace gw::jit
