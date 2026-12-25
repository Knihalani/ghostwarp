// Stub. Prototype: scratchpad moonshot-time-tiling (src/launch_tiler.h tier 1, src/tv2d.h tier 2, src/spectral.h, lift/*.py).
#include "timetile/timetile.h"

namespace gw::timetile {
namespace {
class TimeTile final : public planner::Pass {
 public:
  const char* name() const override { return "time-tile"; }
  int order() const override { return planner::kOrderTimeTile; }
  uint32_t contracts() const override { return GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC; }
  uint32_t min_launches() const override { return 4; }
  bool run(planner::PendingGraph&) override { return false; }
};
}  // namespace
std::unique_ptr<planner::Pass> make_time_tile_pass() { return std::make_unique<TimeTile>(); }
}  // namespace gw::timetile
