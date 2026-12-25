// Stub. Prototype: scratchpad ptx-cuda/frontend/{ptx.h,parser.cpp,lower.cpp}.
#include "ptx/frontend.h"

#include <llvm/IR/Module.h>

#include "base/types.h"

namespace gw::ptx {

struct Ast {};
struct Source::Impl { std::unique_ptr<Ast> ast; std::vector<std::string> kernels; std::vector<GlobalVar> globals; };

Source::Source(std::unique_ptr<Ast> a) : p_(new Impl{std::move(a), {}, {}}) {}
Source::~Source() = default;
Expected<std::shared_ptr<const Source>> Source::parse(std::span<const std::string_view>) { return not_implemented("ptx::Source::parse"); }
std::span<const std::string> Source::kernels() const { return p_->kernels; }
std::span<const GlobalVar> Source::globals() const { return p_->globals; }
uint64_t Source::function_token(std::string_view name) const { return 0x6757ull << 48 | hash_bytes(name.data(), name.size()) >> 16; }
bool Source::has_unresolved_externs(std::string*) const { return false; }
uint64_t Source::hash() const { return 0; }
const Ast& Source::ast() const { return *p_->ast; }

Expected<Lowered> lower(const Source&, std::string_view, llvm::LLVMContext&, const LowerOptions&) { return not_implemented("ptx::lower"); }
Expected<KernelInfo> describe(const Source&, std::string_view) { return not_implemented("ptx::describe"); }
Expected<Lowered> lower_bitcode(std::string_view, std::string_view, llvm::LLVMContext&, const LowerOptions&) { return not_implemented("ptx::lower_bitcode"); }

}  // namespace gw::ptx
