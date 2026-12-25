// reform.h - warp re-formation for divergent loops. FROZEN CONTRACT. Module: reform.
//
// Lanes whose thread leaves a hot loop are refilled with waiting threads, from any block, so vectors stay full. Proposes itself only for
// free_iteration_space() kernels (so never for may_spin) whose summary has a loop with varying_trip, and only with a Guard::OrderFree unless ThreadOrder is Free.
#pragma once
#include <memory>

#include "jit/backend.h"

namespace gw::reform {
std::unique_ptr<jit::Backend> make_reform_backend();
}  // namespace gw::reform
