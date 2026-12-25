// scattered.h - a last repair of vector code before LLVM generates machine code from it.
#pragma once
#include <llvm/IR/Module.h>

namespace gw::jit {

// Gives undefined addresses of masked gathers and scatters a value: null. To be called after optimisation, right before code is generated. LLVM finds out that
// an address is never computed when no thread takes the path, although the mask is only known at run time. It then feels free to use one register for the index
// and for the result of vgatherqps, and that is an illegal instruction even if the mask is empty.
void define_scattered_addresses(llvm::Module& m);

}  // namespace gw::jit
