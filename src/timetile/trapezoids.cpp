#include "timetile/trapezoids.h"

#include <algorithm>

namespace gw::timetile {
namespace {

// The outermost axis below `below` along which tiles are possible.
int next_axis(const Slopes& s, const uint32_t full[3], int below) {
  for (int a = below - 1; a >= 0; a--) if (s.tileable[a] && full[a] > 1) return a;
  return -1;
}

}  // namespace

Schedule make_schedule(const Slopes& slopes, const uint32_t full[3], double bytes, size_t cache, uint32_t slots) {
  constexpr uint32_t kMinChunk = 16;
  constexpr uint32_t kTilesPerSlot = 2;      // some choice for the scheduler when a worker is late
  Schedule best;
  if (!slopes.ok) return best;
  const int split = next_axis(slopes, full, 3), sweep = split < 0 ? -1 : next_axis(slopes, full, split);
  if (split < 0) return best;
  double rest = bytes;                       // bytes of a line along the split and sweep axes
  for (int a = 0; a < 3; a++) if (a != split && a != sweep) rest *= full[a];
  for (uint32_t n = uint32_t(std::min<size_t>(slopes.left.size(), 256)); n >= 2; n = n > 4 ? n * 3 / 4 : n - 1) {
    const size_t s = size_t(split);
    const int64_t shrink = slopes.left[n - 1][s] + slopes.right[n - 1][s];
    const int64_t narrowest = shrink + slopes.reach[s] + 1;  // upright tiles must not vanish, and neighbours of a gap must not see each other
    if (narrowest > int64_t(full[split])) continue;
    Schedule t;
    t.split = split;
    t.sweep = sweep;
    t.launches = n;
    std::copy(full, full + 3, t.full);
    // The width of a tile: twice what the slopes eat, so that upright and upside-down tiles hold the same work, unless that is more than the cache holds.
    int64_t width = std::max<int64_t>(2 * shrink, narrowest);
    if (sweep < 0) {
      if (double(width) * rest > double(cache)) continue;
      width = std::max<int64_t>(width, int64_t(double(cache) / rest));
    } else {
      const int64_t lag = slopes.lag[n - 1][size_t(sweep)];
      double chunk = double(cache) / (double(width) * rest) - double(lag);
      if (chunk < kMinChunk) {               // narrower tiles, down to the smallest legal ones
        width = narrowest;
        chunk = double(cache) / (double(width) * rest) - double(lag);
      }
      if (chunk < kMinChunk) continue;
      t.chunk = uint32_t(std::min<double>(chunk, full[sweep]));
      if (sweep == 0) t.chunk = std::max(kMinChunk, t.chunk / kMinChunk * kMinChunk);
    }
    const int64_t most = std::max<int64_t>(1, int64_t(full[split]) / narrowest);
    int64_t tiles = std::max<int64_t>(1, int64_t(full[split]) / width);
    tiles = std::max<int64_t>(tiles, std::min<int64_t>(most, int64_t(kTilesPerSlot) * slots));
    t.tiles = uint32_t(std::min<int64_t>(tiles, 60000));
    if (t.tiles < slots && n > 4) continue;  // fewer launches, but work for everybody
    return t;
  }
  return best;
}

}  // namespace gw::timetile
