// link.h - turns relocatable ELF objects, as a compiler writes them, into a code image (format.h). No LLVM, no external linker.
//
// This replaces the run-time linker of a JIT (ORC and JITLink) as well: compile to an object in memory, link once, store, map. The next process maps the same bytes.
//
// Input rules: position-independent code (-fPIC or Reloc::PIC_), small code model, no writable data, no thread-local variables. Undefined symbols become
// imports. .eh_frame is dropped: generated code is unwound by longjmp only.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "aot/codec.h"
#include "aot/format.h"
#include "base/kernel_info.h"
#include "base/status.h"
#include "jit/backend.h"

namespace gw::aot {

struct KernelInput {
  KernelInfo info;
  std::vector<int64_t> summary;      // analysis::encode(KernelSummary); may be empty: consumers then know nothing about footprints
  uint64_t content = 0;              // jit::Kernel::content_hash()
};
struct VariantInput {
  uint32_t kernel = 0;               // index into LinkInput::kernels
  jit::CompileSpec spec;
  uint64_t key = 0;                  // spec.key(): passed in so that this file does not need the jit library
  jit::CodeTraits traits;
  float cost = 1;
  std::string entry[kEntryPoints];   // symbol names, empty = not available. kEntryBlocks is mandatory
};
struct LinkInput {
  uint64_t source = 0;
  std::vector<std::string_view> objects;
  std::vector<KernelInput> kernels;
  std::vector<VariantInput> variants;
  const ProgramInfo* program = nullptr;
  std::span<const std::string> symbols;      // global symbols whose place in the image the caller wants to know
  std::vector<uint32_t>* offsets = nullptr;  // receives them, 0 = not defined by any object
};

// Errors: GW_ERROR_NOT_SUPPORTED, naming the section, symbol or relocation that broke an input rule.
Expected<std::string> link_image(const LinkInput& in);

}  // namespace gw::aot
