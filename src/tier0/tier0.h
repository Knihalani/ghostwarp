// tier0.h - code in about a millisecond, without LLVM's back end. FROZEN CONTRACT. Module: reform.
// Emits x86 through asmjit directly from canonical IR (Emitted::native). Anything it does not cover is GW_ERROR_NOT_SUPPORTED.
#pragma once
#include <memory>

#include "jit/backend.h"

namespace gw::tier0 {
std::unique_ptr<jit::Backend> make_tier0_backend();
}  // namespace gw::tier0
