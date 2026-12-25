// tiles.h - cutting the common iteration space of several launches into tiles that fit the L1. Private to the planner and its passes.
#pragma once
#include <cstdint>
#include <span>

#include "analysis/footprint.h"

namespace gw::planner {

inline constexpr size_t kTileBytes = 8192;   // of each array: a handful of them share the L1

struct Tiles {
  uint32_t full[3] = {1, 1, 1};              // extents of the iteration space
  uint32_t step[3] = {1, 1, 1};              // of a tile
  uint32_t count[3] = {1, 1, 1};             // tiles per axis

  uint64_t size() const { return uint64_t(count[0]) * count[1] * count[2]; }
  uint64_t threads() const { return uint64_t(step[0]) * step[1] * step[2]; }  // in a tile, at most
  Box3 first() const { return {{0, 0, 0}, {step[0], step[1], step[2]}}; }
  Box3 box(uint64_t index) const;
};

// Tiles of which each access touches about kTileBytes: whole planes or rows as long as they are short, pieces of single rows otherwise. Axes that may not be
// cut stay whole, however long they are.
Tiles cut_tiles(const uint32_t full[3], const bool may_cut[3], std::span<const analysis::ConcreteAccess> accesses);

// The part of a tile that exists in a launch with these extents. False if there is none.
bool clip(const Box3& tile, const GwLaunch& launch, GwBox* out);

}  // namespace gw::planner
