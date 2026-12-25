// passes.h - factories of the passes that live in this directory.
#pragma once
#include <memory>

#include "planner/pass.h"

namespace gw::planner {
std::unique_ptr<Pass> make_elide_pass();          // elide.cpp: launches, copies and fills whose results nobody can observe
std::unique_ptr<Pass> make_elide_repeats_pass();  // elide.cpp: a launch that repeats an earlier one of the window. Off by default
std::unique_ptr<Pass> make_loops_pass();          // loops.cpp: recorded launch loops, run as a whole
std::unique_ptr<Pass> make_fuse_pass();           // fuse.cpp: aligned launches tile by tile, dead temporaries in scratch memory
std::unique_ptr<Pass> make_place_pass();          // place.cpp: streaming stores
}  // namespace gw::planner
