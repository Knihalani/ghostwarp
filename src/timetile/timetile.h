// timetile.h - tiling repeated launches in time. FROZEN CONTRACT. Module: planner.
//
// Pass "time-tile": a window of launches whose dependence distances are bounded (computed from addresses alone) is executed tile by tile across
// launches. Tier 1 calls the unmodified box entries on trapezoids; tier 2 compiles a vector tile body that computes several time steps per
// load/store from the kernel's IR. Always bit-exact. With GW_CONTRACT_SPECTRAL or GW_CONTRACT_ALGEBRAIC, linear stencils may be advanced by FFT or matrix powers.
#pragma once
#include <memory>

#include "planner/pass.h"

namespace gw::timetile {
std::unique_ptr<planner::Pass> make_time_tile_pass();
}  // namespace gw::timetile
