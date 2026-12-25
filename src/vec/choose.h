// choose.h - which tiles are worth trying for a kernel, from its summary alone. Private to vec, except that the interpreter's bid (src/jit/engine)
// uses instructions_per_thread().
#pragma once
#include <vector>

#include "jit/backend.h"

namespace gw::vec {

// Specs for launches like this one, best guess first. The tuner measures them; the order only decides what it starts with. `base`: isa, contract, entries
// and so on, copied into every proposal.
std::vector<jit::Proposal> choose_tiles(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals,
                                        const jit::CompileSpec& base);

// Instructions that one thread of the launch executes. A guess where trip counts depend on data.
double instructions_per_thread(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals);

// Nanoseconds for one of them: on its own, and as a vector instruction for all lanes of a register.
inline constexpr double kScalarNs = 0.25, kVectorNs = 0.15;

}  // namespace gw::vec
