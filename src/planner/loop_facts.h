// loop_facts.h - how the launches of a recorded loop depend on each other, for all iterations at once. Private to the planner and its passes.
#pragma once
#include <vector>

#include "planner/distance.h"
#include "runtime/op.h"

namespace gw::planner {

struct LoopFacts {
  struct Item {                      // one launch of the body
    analysis::ConcreteFootprint fp;  // in iteration 0
    std::vector<int64_t> step;       // per access: bytes by which it moves from one iteration to the next
    bool params_move = false;        // some parameter differs between iterations, be it an address or not
  };
  std::vector<Item> body;
  // False: a footprint is unknown, or does not move in a straight line. Nothing below holds then.
  bool known = false;
  // No launch of an iteration conflicts with any launch of another one.
  bool iterations_independent = false;
  // Distances between the threads of any two launches of the loop, of the same or of different iterations, that must keep their order.
  DistanceBox threads;
};

LoopFacts facts_about(const rt::LaunchLoop& loop);

}  // namespace gw::planner
