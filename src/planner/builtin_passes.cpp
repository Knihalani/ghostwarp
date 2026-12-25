// The list of passes that ship with the engine. One line per pass; bit positions in gwLaunchReport::passes follow Pass::order().
#include "lift/lift.h"
#include "planner/passes.h"
#include "planner/planner.h"
#include "timetile/timetile.h"

namespace gw::planner {
std::vector<std::unique_ptr<Pass>> builtin_passes() {
  std::vector<std::unique_ptr<Pass>> v;
  v.push_back(make_elide_pass());
  v.push_back(make_elide_repeats_pass());
  v.push_back(lift::make_lift_pass());
  v.push_back(timetile::make_time_tile_pass());
  v.push_back(make_loops_pass());
  v.push_back(make_fuse_pass());
  v.push_back(make_place_pass());
  return v;
}
}  // namespace gw::planner
