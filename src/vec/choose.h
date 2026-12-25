// choose.h - which tiles are worth trying for a kernel, from its summary alone. Private to vec.
#pragma once
#include <vector>

#include "jit/backend.h"

namespace gw::vec {

// Specs for launches like this one, best guess first. The tuner measures them; the order only decides what it starts with. `base`: isa, contract, entries
// and so on, copied into every proposal.
std::vector<jit::Proposal> choose_tiles(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals,
                                        const jit::CompileSpec& base);

}  // namespace gw::vec
