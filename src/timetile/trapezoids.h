// trapezoids.h - the shape of tiles through time and the order in which they run. Private to time tiling.
//
// One axis is split between the workers in two phases. First the upright tiles, which shrink from launch to launch, all at the same time; then the
// upside-down ones that fill the gaps between them and grow. Inside a tile, the next axis is swept in chunks, each running through all launches and lagging behind
// a little more with every launch, so that only a chunk has to stay in the L2, not the whole tile.
#pragma once
#include <cstdint>
#include <span>

#include "timetile/slopes.h"

namespace gw::timetile {

struct Schedule {
  int split = -1;                            // axis shared out between the workers; -1: not possible
  int sweep = -1;                            // axis swept in chunks; -1: none
  uint32_t launches = 0;                     // run through by each tile
  uint32_t full[3] = {1, 1, 1};              // iteration space
  uint32_t tiles = 1;                        // upright ones
  uint32_t chunk = 0;                        // threads along the sweep axis
};

// The deepest schedule whose working set stays inside `cache` bytes, for at most slopes.left.size() launches. bytes: touched per thread of the iteration
// space by all launches together, counting each array once. split == -1 if fewer than two launches fit.
Schedule make_schedule(const Slopes& slopes, const uint32_t full[3], double bytes, size_t cache, uint32_t slots);

// Calls fn(k, box) for all parts of tile `index`, in order. inverted: the upside-down tile that follows border index + 1.
template <class F> void for_parts(const Schedule& s, const Slopes& slopes, uint32_t index, bool inverted, const F& fn) {
  const auto border = [&](uint32_t c) { return int64_t(uint64_t(s.full[s.split]) * c / s.tiles); };
  const int64_t sweep_end = s.sweep < 0 ? 1 : int64_t(s.full[s.sweep]) + slopes.lag[s.launches - 1][size_t(s.sweep)];
  const int64_t step = s.sweep < 0 ? 1 : s.chunk;
  const size_t split = size_t(s.split);
  for (int64_t at = 0; at < sweep_end; at += step) {
    for (uint32_t k = 0; k < s.launches; k++) {
      Box3 box{{0, 0, 0}, {s.full[0], s.full[1], s.full[2]}};
      int64_t lo, hi;
      if (inverted) {
        lo = border(index + 1) - slopes.right[k][split];
        hi = border(index + 1) + slopes.left[k][split];
      } else {
        lo = index == 0 ? 0 : border(index) + slopes.left[k][split];
        hi = index + 1 == s.tiles ? s.full[split] : border(index + 1) - slopes.right[k][split];
      }
      lo = lo < 0 ? 0 : lo;
      hi = hi > int64_t(s.full[split]) ? int64_t(s.full[split]) : hi;
      if (lo >= hi) continue;
      box.lo[split] = uint32_t(lo);
      box.hi[split] = uint32_t(hi);
      if (s.sweep >= 0) {
        const size_t sweep = size_t(s.sweep);
        const int64_t from = at - slopes.lag[k][sweep], to = from + step;
        if (to <= 0 || from >= int64_t(s.full[sweep])) continue;
        box.lo[sweep] = uint32_t(from < 0 ? 0 : from);
        box.hi[sweep] = uint32_t(to > int64_t(s.full[sweep]) ? int64_t(s.full[sweep]) : to);
      }
      fn(k, box);
    }
  }
}

}  // namespace gw::timetile
