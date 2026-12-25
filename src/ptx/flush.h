// flush.h - small passes over freshly lowered IR, and the .ftz decision. Private to src/ptx.
#pragma once
#include "base/kernel_info.h"
#include "ptx/kernel_view.h"

namespace llvm { class Function; }

namespace gw::ptx {

// How the kernel gets its .ftz semantics, see KernelInfo::ftz: from MXCSR if all its fp32 arithmetic is .ftz and there is no fp64, explicitly
// if only some of it is.
FtzMode choose_ftz_mode(const KernelView& view);

// While lowering, a flush of a subnormal number is a call of this function: float (float).
inline constexpr const char* kFlush = "ptx.flush";
// Turns these calls into arithmetic, or into nothing where the hardware does it or the value cannot be subnormal.
void resolve_flushes(llvm::Function& f, FtzMode mode);

// A private variable that is read before it is written gives undef, and branching on undef is undefined behaviour: reads 0 instead.
void remove_undefined_operands(llvm::Function& f);

// Folds what is obvious (x + 0) and removes instructions whose results nobody uses: address arithmetic that rebuild_addresses() replaced, for example.
void tidy(llvm::Function& f);

// Loads from the parameter block get !invariant.load.
void mark_parameter_loads(llvm::Function& f);

}  // namespace gw::ptx
