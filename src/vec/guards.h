// guards.h - "if (inside) { ... }" around a whole kernel. Private to vec.
#pragma once
#include "vec/ir_util.h"

namespace gw::vec {

// Kernels usually begin with a test of their position: x < n, x > 0 && x < w - 1. For a kernel that knows its position only as a global id, the loops around the
// tiles can leave those threads out, and the tiles need no masks. Such tests are taken out of `f` and written down as
//   gw.vec.clip(axis, lo, hi)     only threads with lo <= gid.axis < hi (i64, launch-invariant) do anything
//   gw.vec.clip(axis, hole)       threads with gid.axis == hole do nothing; at most one per axis
// The calls are where the tests were; their arguments can be computed anywhere (rebuild_invariant() in prepare.h).
void clip_guards(llvm::Function& f);

}  // namespace gw::vec
