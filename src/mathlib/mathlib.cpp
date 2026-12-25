// Stub. Prototype: scratchpad mathprim/vmath (widener, coefficients, exhaustive checker).
#include "mathlib/mathlib.h"

#include <llvm/IR/Function.h>

namespace gw::mathlib {
std::span<const FunctionInfo> functions() { return {}; }
const FunctionInfo* lookup(std::string_view) { return nullptr; }
llvm::Function* declare_vector(llvm::Module&, std::string_view, uint32_t, bool) { return nullptr; }
gwResult link(llvm::Module&, Isa) { return set_error(not_implemented("mathlib::link")); }
std::span<const Symbol> symbols() { return {}; }
bool eval(const FunctionInfo&, const void*, void*) { return false; }
}  // namespace gw::mathlib
