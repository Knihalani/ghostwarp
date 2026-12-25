// vec.h - whole-function vectorisation over GPU threads. FROZEN CONTRACT. Module: vec.
//
// `wfv` handles every kernel the engine accepts: arbitrary (also irreducible) control flow, barriers by suspension or whole-block tiles, warp
// operations on 32-lane warps, atomics, shared and private memory. `scalar` runs one thread at a time with the same barrier driver: simple enough to
// trust, used as fallback and as reference in this module's tests.
//
// KernelInfo::may_spin (threads wait for each other through memory): both back ends run the threads of a block in ascending order, call gw_rt_spin in every loop
// that can wait, and wfv may refuse such kernels, except for loops whose lanes all make progress independently (lock-free retry loops around cmpxchg).
#pragma once
#include <memory>

#include "jit/backend.h"

namespace gw::vec {
std::unique_ptr<jit::Backend> make_wfv_backend();
std::unique_ptr<jit::Backend> make_scalar_backend();
}  // namespace gw::vec
