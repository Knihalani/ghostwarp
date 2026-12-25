// temporal.h - sweeps blocks of launches of one stencil over a grid with temporal vectors (row_code.h). Private to time tiling.
//
// For launches k = 0, 1, 2, ... that read buffer k % 2 and write buffer (k + 1) % 2. Cells of the rim, `radius` wide, are never written; each launch sees the
// rim of its own input. A block advances some rows by up to 32 launches in one pass over memory, from the state after an even number of launches in
// one buffer to a later such state in the other buffer. Blocks that start from the same state do not depend on each other: they compute what they need of their surroundings again.
//
// This header is included by a file compiled for AVX-512: no inline functions here.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "timetile/row_code.h"

namespace gw::timetile {

struct TemporalGrid {
  float* buffer[2];                  // the corner of the grid, rim included, in both buffers
  const float* rim[2];               // where launches find the rim after an even and after an odd number of launches: normally the same two pointers
  int64_t pitch;                     // floats from row to row
  int nx, ny;                        // cells, rim included
  int radius;
  // Source arrays: cell (x, y) is source[k][y * source_pitch[k] + x], and only cells that are not in the rim exist.
  int sources;
  const float* source[kMaxSources];
  int64_t source_pitch[kMaxSources];
  const float* uniforms;
  RowCode code, lifted;              // lifted: null functions if it may not be used (can_lift())
  bool stream;                       // write around the caches: for grids that do not fit into them

  // What is known about the cells: one byte of CellFlags per window of kWindowColumns x kWindowRows cells, window_flags(nx, ny) of them.
  uint8_t* seen;                     // the state before the block. Contains what mark_rim() found, and the interior unless `look` is set
  uint8_t* made;                     // the state after it: the block adds the windows that it computes
  bool look;                         // the block looks at the cells it reads and completes `seen`
};
enum { kWindowColumns = 64, kWindowRows = 32 };
enum CellFlags {
  // Only with `lifted`. Rows whose cells may meet tiny values are computed with lifted arithmetic. That is not allowed for huge values, so this flag must be right.
  kTinyCells = 1,
  kHugeCells = 2,
  kChangedCells = 4,                 // only in `made`: some cell differs from the state before the block
};

size_t window_flags(int nx, int ny);
// Adds the cells of the rims of both buffers to flags.
void mark_rim(const TemporalGrid& grid, uint8_t* flags);

// Scratch memory that sweep_block needs for that many rows; any alignment.
size_t block_scratch_bytes(int radius, int sources, int rows, int pairs);

// Advances the cells [x0, x1) x [y0, y1), none of them rim, by 2 * pairs launches: `from` is the buffer that holds the state before. pairs: 1 .. kLanes.
// Requires AVX-512 F and DQ, and nx, ny > 2 * radius.
void sweep_block(const TemporalGrid& grid, int from, int x0, int x1, int y0, int y1, int pairs, void* scratch);

}  // namespace gw::timetile
