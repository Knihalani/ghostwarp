// Stub.
#include "jit/canonical.h"

#include <llvm/IR/Module.h>

namespace gw::jit {
Expected<llvm::Function*> canonicalise(llvm::Module&, KernelInfo*) { return not_implemented("jit::canonicalise"); }
const char* verify_canonical(const llvm::Function&, const KernelInfo&) { return nullptr; }
void expand_arithmetic_intrinsics(llvm::Module&) {}
}  // namespace gw::jit
