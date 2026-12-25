#include "dense/check.h"

#include <algorithm>
#include <cstdlib>

namespace gw::dense {

Footprint Footprint::of(const void* p, int64_t rows, int64_t cols, int64_t rs, int64_t cs, size_t element) {
  Footprint f;
  if (rows <= 0 || cols <= 0) return f;
  const int64_t size = int64_t(element);
  int64_t down = (rows - 1) * rs * size, across = (cols - 1) * cs * size;
  f.begin = uintptr_t(p) + uintptr_t(std::min<int64_t>(down, 0) + std::min<int64_t>(across, 0));
  down = std::abs(down);
  across = std::abs(across);
  f.end = f.begin + uintptr_t(down + across + size);
  // Seen as lines (rows or columns, whichever stride is larger) of `width` bytes, `period` apart.
  const bool lines_are_rows = std::abs(rs) >= std::abs(cs);
  f.period = uint64_t(std::abs(lines_are_rows ? rs : cs) * size);
  f.width = uint64_t((lines_are_rows ? across : down) + size);
  if (f.width > f.period) f.period = f.width = 0;
  return f;
}

bool overlap(const Footprint& a, const Footprint& b) {
  if (a.begin == a.end || b.begin == b.end || a.end <= b.begin || b.end <= a.begin) return false;
  // Columns of one array of structures, or halves of one matrix side by side, interleave without sharing a byte.
  if (a.period == 0 || a.period != b.period) return true;
  if (b.begin < a.begin) return overlap(b, a);                         // so that the distance is not negative
  const uint64_t distance = uint64_t(b.begin - a.begin) % a.period;    // from a line of a to the next line of b
  return distance < a.width || distance + b.width > a.period;
}

bool aliases_itself(int64_t rows, int64_t cols, int64_t rs, int64_t cs) {
  rs = std::abs(rs);
  cs = std::abs(cs);
  if (rows > 1 && cols > 1) return rs >= cs ? rs < (cols - 1) * cs + 1 || cs == 0 : cs < (rows - 1) * rs + 1 || rs == 0;
  return (rows > 1 && rs == 0) || (cols > 1 && cs == 0);
}

}  // namespace gw::dense
