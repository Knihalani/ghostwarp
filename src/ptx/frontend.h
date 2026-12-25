// frontend.h - from PTX text to canonical scalar LLVM IR. FROZEN CONTRACT. Module: ptx.
//
// This is the only PTX parser and the only lowering in the engine. (tests/oracle has its own, on purpose: it must not share our mistakes.)
// The AST (src/ptx/ast.h) is private to this module and to src/interp.
#pragma once
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/kernel_info.h"
#include "base/status.h"

namespace llvm { class LLVMContext; class Module; }

namespace gw::ptx {

struct Ast;  // ast.h

// A module-scope .global or .const variable.
struct GlobalVar {
  std::string name;
  uint64_t size = 0;                 // bytes; 0 for an unsized extern array
  uint32_t align = 1;
  bool is_const = false, is_extern = false, is_managed = false;
  std::vector<char> init;            // empty = zero-initialised; otherwise exactly `size` bytes with relocation slots zeroed
  struct Reloc { uint64_t offset; std::string symbol; int64_t addend; bool is_function; };  // 8 bytes at offset := address(symbol) + addend, or, for a
                                                                                            // function, function_token(symbol)
  std::vector<Reloc> relocs;
};

// Parsed and linked PTX. Immutable, thread-safe, cheap to share.
class Source {
 public:
  // Several texts are linked: .extern declarations bind to definitions in the other texts, .weak duplicates collapse, static names
  // of different texts do not collide. Unknown directives are ignored with a log line; unknown instructions become an error only when a
  // kernel that reaches them is lowered or interpreted.
  // Errors: GW_ERROR_INVALID_PTX with "line N: ..." of the offending text.
  static Expected<std::shared_ptr<const Source>> parse(std::span<const std::string_view> texts);

  std::span<const std::string> kernels() const;        // entry names in file order
  std::span<const GlobalVar> globals() const;
  // The value of a device function's address (vtables, function tables, `&f` in kernels): the top 16 bits are 0x6757, so it is no user address, the rest a hash of the
  // name. Same name, same token, in every kernel, program and process; parse() refuses a program in which two address-taken functions collide.
  uint64_t function_token(std::string_view name) const;
  bool has_unresolved_externs(std::string* names) const;  // externs that are neither math functions nor runtime symbols
  uint64_t hash() const;                               // of the normalised text: comments and whitespace do not matter. Disk-cache key
  const Ast& ast() const;

  Source(std::unique_ptr<Ast>);
  ~Source();

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

struct LowerOptions {
  bool contract = false;             // GW_CONTRACT_FMA: unmarked fp add/sub/mul carry `contract`
};
struct Lowered {
  std::unique_ptr<llvm::Module> module;  // form "after lowering" of base/kernel_ir.h: the kernel, everything it can reach, declarations of globals
  KernelInfo info;                       // flags of the entry alone, no slots; canonicalisation completes it. Indirect calls are already switches over tokens
};
// Lowers one kernel into its own module, so that kernels compile independently. Thread-safe with one LLVMContext per call.
// Errors: GW_ERROR_NOT_FOUND, GW_ERROR_NOT_SUPPORTED ("line N: tex.2d ..."), GW_ERROR_INVALID_PTX.
Expected<Lowered> lower(const Source& src, std::string_view kernel, llvm::LLVMContext& ctx, const LowerOptions& opts = {});

// Parameter layout without lowering (names, offsets, sizes; kinds come from .ptr attributes and a use scan).
Expected<KernelInfo> describe(const Source& src, std::string_view kernel);

// Device bitcode (nvptx64, as embedded by clang) to the same canonical form. Kernels are recognised by nvvm.annotations or the
// ptx_kernel calling convention. nvvm intrinsics map to the names in base/kernel_ir.h.
Expected<Lowered> lower_bitcode(std::string_view bitcode, std::string_view kernel, llvm::LLVMContext& ctx, const LowerOptions& opts = {});

}  // namespace gw::ptx
