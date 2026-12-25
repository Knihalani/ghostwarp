#include "planner/planner.h"
#include "support/gw_test.h"

using namespace gw;

namespace {
struct Probe : planner::Pass {
  const char* name() const override { return "probe"; }
  int order() const override { return 450; }
  bool default_on() const override { return false; }
  bool run(planner::PendingGraph&) override { return false; }
};
}  // namespace

TEST(PlannerContract, PassesAreOrderedAndSwitchable) {
  planner::add_pass(std::make_unique<Probe>());
  auto v = planner::list_passes();
  ASSERT_GE(v.size(), 3u);
  for (size_t i = 1; i < v.size(); i++) EXPECT_LE(v[i - 1].order, v[i].order);
  EXPECT_FALSE(planner::set_pass_enabled("no-such-pass", true));
  EXPECT_TRUE(planner::set_pass_enabled("probe", true));
  bool found = false;
  for (auto& p : planner::list_passes()) if (std::string_view(p.name) == "probe") { found = true; EXPECT_TRUE(p.enabled); }
  EXPECT_TRUE(found);
}
