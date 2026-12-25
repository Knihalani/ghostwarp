// slopes.h - how steep the sides of a tile through time have to be. Private to time tiling.
//
// Launches k = 0, 1, 2, ... run on the same iteration space, and a thread of launch j may need what threads of earlier launches at a bounded distance have
// written. If tile borders move away from the tile by at least that distance per launch, a tile can run through all launches without looking at its
// neighbours. The borders follow from distances between addresses alone, for reads after writes, writes after reads and writes after writes alike.
#pragma once
#include <array>
#include <span>
#include <vector>

#include "analysis/footprint.h"

namespace gw::timetile {

struct Slopes {
  using Offsets = std::array<int64_t, 3>;    // threads, per axis

  bool ok = false;
  const char* why = "";                      // !ok: the reason, for the log
  bool tileable[3] = {false, false, false};  // axes with bounded distances
  // Per launch, non-decreasing: a tile that covers [a, b) of an axis at the start may run launch k on [a + left, b - right) without its neighbours.
  std::vector<Offsets> left, right;
  // Per launch: chunks that sweep along an axis from low to high must lag behind by this much.
  std::vector<Offsets> lag;
  Offsets reach{0, 0, 0};                    // longest distance of all
};

// Longer distances make an axis untileable: a wrap-around, for example.
inline constexpr int64_t kMaxDistance = 64;

// The footprints must be known and order-free. Launches with equal footprints should share the same object: pairs are looked at only once.
Slopes slopes_of(std::span<const analysis::ConcreteFootprint* const> launches);

}  // namespace gw::timetile
