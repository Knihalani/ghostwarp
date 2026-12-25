// sort_action.h - replaces a whole sorting network, a few hundred launches, by one call of the library's sort. Private to lift.
#pragma once
#include <atomic>
#include <memory>
#include <vector>

#include "lift/sort_step.h"
#include "planner/pass.h"

namespace gw::lift {

// What is known about a sequence of launches that was proven to be a sort. The first time, it also runs as submitted, on a copy, and the results are compared.
struct SortRecord {
  enum State : int { Untested, Trusted, Wrong };
  std::atomic<int> state{Untested};
};

struct SortJob {
  std::vector<rt::LaunchOp> launches;  // in order; their parameters stay valid until they have retired
  uintptr_t keys = 0;
  SortStep::Key key = SortStep::Key::I32;
  int log_n = 0;
  bool descending = false;
  std::shared_ptr<SortRecord> record;
};
std::unique_ptr<planner::Action> make_sort_action(SortJob job);

}  // namespace gw::lift
