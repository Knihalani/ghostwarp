// canonical.h - scalar normalisation shared by every consumer of kernel IR. FROZEN CONTRACT. Module: jit.
#pragma once
#include "base/kernel_info.h"
#include "base/kernel_ir.h"
#include "base/status.h"

namespace llvm { class Function; class Module; }

namespace gw::jit {

// Turns the output of ptx::lower into the canonical form described in base/kernel_ir.h: inlines, promotes memory, simplifies, unifies
// returns, loads every slot once in the entry block, removes everything unreachable from the kernel, then recomputes the flags in *info and fills
// info->globals and info->slots. Value-preserving on every bit. Deterministic. Idempotent: canonical input comes back unchanged. Returns the kernel function
// inside `m`.
Expected<llvm::Function*> canonicalise(llvm::Module& m, KernelInfo* info);

// Structural check of the contract, for tests and for GW_LOG>=2 builds: nullptr if fine, else what is wrong. Includes: %shared is the last argument of every
// barrier and of gw.warp.sync; loads from .const variables are invariant; no indirect call; slots and their loads agree.
const char* verify_canonical(const llvm::Function& f, const KernelInfo& info);

// Lowers all gw.* intrinsics that need no knowledge of other threads (fmin, rnd, approx, isspace, ...) in place to x86-friendly IR. Shared by
// the scalar, wfv and reform back ends so that they agree bit for bit. Works on scalar and on vector calls (name suffix ".v<N>").
void expand_arithmetic_intrinsics(llvm::Module& m);

}  // namespace gw::jit
