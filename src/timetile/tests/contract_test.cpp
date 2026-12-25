#include "support/gw_test.h"
#include "timetile/timetile.h"

TEST(TimeTileContract, DescribesItself) {
  auto p = gw::timetile::make_time_tile_pass();
  EXPECT_STREQ(p->name(), "time-tile");
  EXPECT_EQ(p->order(), gw::planner::kOrderTimeTile);
}
