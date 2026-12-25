#include "planner/tiles.h"

#include <algorithm>

#include "planner/distance.h"

namespace gw::planner {
namespace {

// The most bytes that one access touches in a tile. An access that does not depend on the global id reads a table, whose size does not depend on the tile.
size_t bytes_per_access(const Tiles& t, std::span<const analysis::ConcreteAccess> accesses) {
  size_t most = 0;
  for (analysis::ConcreteAccess a : accesses) {
    if (!a.gid_affine) continue;
    a.guard = t.first();
    most = std::max(most, touched_by(a, t.first()).size());
  }
  return most;
}

}  // namespace

Box3 Tiles::box(uint64_t index) const {
  const uint64_t at[3] = {index % count[0], index / count[0] % count[1], index / count[0] / count[1]};
  Box3 b;
  for (int k = 0; k < 3; k++) {
    b.lo[k] = uint32_t(at[k] * step[k]);
    b.hi[k] = uint32_t(std::min<uint64_t>(full[k], (at[k] + 1) * step[k]));
  }
  return b;
}

Tiles cut_tiles(const uint32_t full[3], const bool may_cut[3], std::span<const analysis::ConcreteAccess> accesses) {
  constexpr uint32_t kWholeVectors = 64;     // threads: no tile ends inside a vector of any element type
  constexpr uint64_t kFewestThreads = 256;   // a tile with less work than that is mostly overhead
  Tiles t;
  std::copy(full, full + 3, t.full);
  std::copy(full, full + 3, t.step);
  for (int k = 2; k >= 0; k--) {
    const size_t whole = bytes_per_access(t, accesses);
    if (whole <= kTileBytes) break;
    if (t.full[k] == 1 || !may_cut[k]) continue;
    t.step[k] = 1;
    const size_t one = bytes_per_access(t, accesses);
    if (one > kTileBytes) {                  // a single plane or row is still too much: cut the next axis as well
      // Unless that does not help. If coordinates are clamped to the image, the footprint of a pixel is the image, and the tiles would end up as single pixels.
      if (one > whole / 2 || k == 0) t.step[k] = t.full[k];
      continue;
    }
    t.step[k] = 2;
    const size_t more = std::max<size_t>(1, bytes_per_access(t, accesses) - one);
    t.step[k] = uint32_t(std::min<size_t>(t.full[k], 1 + (kTileBytes - one) / more));
    if (k == 0) t.step[0] = std::min(t.full[0], std::max(kWholeVectors, t.step[0] - t.step[0] % kWholeVectors));
  }
  if (t.threads() < kFewestThreads) std::copy(full, full + 3, t.step);
  for (int k = 0; k < 3; k++) t.count[k] = (t.full[k] + t.step[k] - 1) / t.step[k];
  return t;
}

bool clip(const Box3& tile, const GwLaunch& launch, GwBox* out) {
  bool some = true;
  for (int k = 0; k < 3; k++) {
    out->lo[k] = tile.lo[k];
    out->hi[k] = std::min(tile.hi[k], launch.grid[k] * launch.block[k]);
    some &= out->lo[k] < out->hi[k];
  }
  return some;
}

}  // namespace gw::planner
