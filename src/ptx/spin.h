// spin.h - does a kernel wait in a loop for what another thread writes? See `progress` in base/kernel_ir.h and KernelInfo::may_spin.
#pragma once

namespace llvm { class Module; }

namespace gw::ptx {

// True if some loop may only end because another thread writes: its exits depend on the result of an atomic operation, on a volatile load, or on a load
// from memory that the kernel writes too, and no counter bounds it. Conservative: true when in doubt, with one exception. Loads and stores through different
// pointer parameters count as different memory, although a caller could pass the same pointer twice: a loop that waits on a plain load does not survive
// a compiler, and hash probes and list walks over read-only tables are common.
// Works on lowered and on canonical IR; the answer is better after inlining.
bool may_spin(const llvm::Module& m);

}  // namespace gw::ptx
