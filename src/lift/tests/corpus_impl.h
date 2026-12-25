// corpus_impl.h - shared by corpus.cpp and mutate.cpp.
#pragma once
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>

#include "corpus.h"
#include "support/mini_jit.h"

namespace gwt {

struct Corpus::Impl {
  llvm::LLVMContext context;
  std::unique_ptr<llvm::Module> module;
  std::string text;                     // what run_plain compiles
  std::unique_ptr<MiniJit> jit;         // compiled on first use
  bool metered = false;                 // every basic block calls @burn, which ends kernels that run too long
  std::vector<char> shared = std::vector<char>(48 * 1024 + 64);

  std::string canonical_text() const {
    std::string s;
    llvm::raw_string_ostream out(s);
    module->print(out, nullptr);
    return s;
  }
};

}  // namespace gwt
