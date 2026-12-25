// agree.h - a second copy of the rest of the kernel for tiles whose threads all take the same way. Private to vec.
//
// Many kernels ask whether a thread is at the edge of a grid. That splits the threads of a few tiles; in all others everybody goes on in the interior. There
// the copy needs no masks and no blends, and it does not pass through the code for the edge.
#pragma once
#include "vec/ir_util.h"
#include "vec/tile.h"

namespace gw::vec {

// For full tiles of a prepared kernel without suspend points. The copies have at most `budget` instructions in all. True if there are any.
bool copy_agreeing_paths(llvm::Function& f, const TileConfig& config, int budget, PassRunner& passes);

}  // namespace gw::vec
