// Expressions share their parts. A kernel that uses a value twice, that result twice, and so on, has few nodes and an astronomical number of ways to them. The analysis
// runs on the compile thread: a walk that takes every way would hold up all later compilation, and one core, for good.
#include <gtest/gtest.h>

#include "lift/patterns.h"

using namespace gw;
using namespace gw::lift;

namespace {

// x = x * x + 1, 200 times.
E towers_of_squares(E x) {
  for (int i = 0; i < 200; i++) x = make_raw_op(Op::FAdd, Ty::F32, {make_raw_op(Op::FMul, Ty::F32, {x, x}), make_float(1, Ty::F32)});
  return x;
}

}  // namespace

TEST(Expressions, SharedPartsAreVisitedOnce) {
  Context context;
  const Activate activate(&context);
  const int s = new_symbol(SymbolKind::Base, "p"), other = new_symbol(SymbolKind::Base, "q");
  const E load = make_load(symbol(s), Ty::F32), x = towers_of_squares(load);
  EXPECT_TRUE(depends_on(x, s));
  EXPECT_FALSE(depends_on(x, other));
  EXPECT_EQ(loads_in(x), std::vector<E>{load});
  EXPECT_TRUE(folds_in(x).empty());
  EXPECT_EQ(detach(x), x);
  EXPECT_LT(to_string(x).size(), 100000u);
  EXPECT_LT(context.visits, 10000);
}

// Walks that cannot remember where they have been, because they compare two expressions, are limited.
TEST(Expressions, EveryWalkEnds) {
  Context context;
  const Activate activate(&context);
  EXPECT_THROW(for (;;) count_visit(), Refusal);
}
