// linear_index.h - kernels that are launched over one long axis and find their row and column themselves:  x = i % width, y = i / width. Private to vec.
//
// Taken literally, x and y are divisions in every lane, and an address such as b[k * n + x] is a gather. But as long as i does not cross the end of a row, y is the
// same for all lanes and x counts up like i. So the loops around the tiles go through rows and columns, which become the global ids y and x of the kernel, and
// i = y * width + x. Rows of tiles are then rows of the matrix, too, and register blocking works as for a two-dimensional launch.
#pragma once
#include "vec/tile.h"

namespace gw::vec {

// For kernels in which the global id x is the only position along x and y. If they divide it by a value that all threads of the launch share, rewrites them as
// described and leaves a gw.vec.rows(width) in the entry block. Clips that exist already on axis x are renamed to kLinearAxis: they are about i. False: nothing changed.
bool split_linear_index(llvm::Function& f);

inline constexpr int kLinearAxis = 3;

}  // namespace gw::vec
