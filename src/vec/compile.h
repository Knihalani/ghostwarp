// compile.h - from a canonical kernel to finished host IR: what both back ends of this module share. Private to vec.
#pragma once
#include "jit/backend.h"
#include "vec/tile.h"

namespace gw::vec {

// Bits of CompileSpec::loop_mode for wfv.
inline constexpr uint8_t kDirectAtomics = 1;  // device atomics without the cache of combine.h, for targets that are spread widely
inline constexpr uint8_t kSplitRows = 2;      // go through rows and columns if the kernel computes them from a linear index, see linear_index.h

// Produces all entries of `spec` that are possible for the kernel. `one_thread`: tiles of a single thread. Never throws.
Expected<jit::Emitted> compile(jit::BackendInput in, const jit::CompileSpec& spec, bool one_thread);

// The shape of the tiles for kernels that run block by block, for a wanted tile: respects warps, and whole blocks only where the block is known and fits.
TileConfig block_tile(const jit::CompileSpec& spec, bool has_warp_ops);

}  // namespace gw::vec
