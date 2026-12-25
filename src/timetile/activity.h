// activity.h - which parts of a grid have to be computed again. Private to time tiling.
//
// If the cells that the result of a block depends on are bit for bit what they were one block earlier, so is the result; and as blocks alternate between two
// buffers, the output buffer still holds it. Regions of zeros, regions that have converged, and everything that oscillates with a period that divides the length of
// a block need no work at all. Exact, for blocks of equal length with the same parameters and the same rim.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace gw::timetile {

struct Rect {                                // windows, half-open
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  int64_t area() const { return int64_t(x1 - x0) * (y1 - y0); }
  bool overlaps(const Rect& o) const { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

// A grid of windows, `across` per row.
struct WindowGrid {
  int across = 0, down = 0;
  size_t size() const { return size_t(across) * size_t(down); }
};

// Windows within rx, ry of a window whose flags contain `bit`.
std::vector<uint8_t> spread(const WindowGrid& g, std::span<const uint8_t> flags, uint8_t bit, int rx, int ry);

// Disjoint rectangles that contain all windows with active != 0. A rectangle of w x h windows costs (w + extra_x) * (h + extra_y), because it recomputes something of its
// surroundings. A single rectangle, the whole grid, unless several are clearly cheaper.
std::vector<Rect> cover(const WindowGrid& g, std::span<const uint8_t> active, double extra_x, double extra_y);

// Cuts large rectangles into bands, so that `workers` can share the work evenly; the most expensive ones come first. A band has min_rows to max_rows rows, unless
// its rectangle has fewer.
void share_out(std::vector<Rect>* rects, int workers, int min_rows, int max_rows, double extra_x, double extra_y);

}  // namespace gw::timetile
