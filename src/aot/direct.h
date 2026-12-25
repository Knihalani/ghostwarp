// direct.h - the simplest useful code generator: loops around the kernel, vectorised by LLVM's loop vectoriser. Needs LLVM.
//
// For kernels with a free iteration space only. gwaot uses it for code that works for every grid and block, next to what the real back ends propose, and it is
// the stand-in while those are not finished. Threads of a launch have no order, so the loop over them is declared free of dependences: lanes run the kernel's memory
// accesses in program order, which is one of the interleavings a GPU could produce.
#pragma once
#include <memory>

#include "jit/backend.h"

namespace gw::aot {
std::unique_ptr<jit::Backend> make_direct_backend();
}  // namespace gw::aot
