// Expressions share their parts. A kernel that uses a value twice, that result twice, and so on, has few nodes and an astronomical number of ways to them. The analysis
// runs on the compile thread: a walk that takes every way would hold up all later compilation, and one core, for good.
#include <gtest/gtest.h>

#include "lift/patterns.h"
#include "lift/real.h"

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

// The same for quotients, whose dividends contain quotients: x = (x >> 1) + (x >> 2) + i, 40 times. With a condition, because without one the bounds are stored.
TEST(Expressions, QuotientsShareTheirDividends) {
  for (const bool condition : {false, true}) {
    Context context;
    const Activate activate(&context);
    const Poly i = symbol(new_symbol(SymbolKind::Free, "i", 0, 1 << 20));
    const Assume below(condition ? std::vector<E>{make_ge0(constant(1000) - i)} : std::vector<E>());
    Poly x = i;
    for (int n = 0; n < 40; n++) x = floor_div(x, 2) + floor_div(x, 4) + i;
    const Bounds b = range(x);
    EXPECT_EQ(int64_t(b.lo), 0);
    EXPECT_GE(int64_t(b.hi), 4000 - 40);  // the fixed point is 4 i
    EXPECT_LT(to_string(x).size(), 100000u);
    EXPECT_EQ(to_string(floor_div(i, 4)), "((i)/4)");
    EXPECT_LT(context.visits, 1000000);
  }
}

// The average of 25 pixels without their low bits. The quotients can be eliminated in 25! orders.
TEST(Expressions, ManyQuotientsInOneSum) {
  Context context;
  const Activate activate(&context);
  Poly sum;
  for (int n = 0; n < 25; n++) sum = sum + floor_div(symbol(new_symbol(SymbolKind::Free, "pixel", 0, 255)), 8) * 8;
  const Bounds b = range(sum);
  EXPECT_EQ(int64_t(b.lo), 0);
  EXPECT_EQ(int64_t(b.hi), 25 * 248);
  floor_div(sum, 25);
  EXPECT_LT(context.visits, 1000000);
}

TEST(Expressions, RealNormalFormsShareTheirParts) {
  Context context;
  const Activate activate(&context);
  const E load = make_load(symbol(new_symbol(SymbolKind::Base, "p")), Ty::F32);
  Real real;
  E sum = load, square = load;
  for (int n = 0; n < 40; n++) sum = make_raw_op(Op::FAdd, Ty::F32, {sum, sum});
  EXPECT_EQ(real.key(real.of(sum)), real.key(Real::multiply(real.of(load), real.of(make_float(1099511627776.0, Ty::F32)))));
  // The power 2^32 does not fit an int. It must not become the power 0, which is the number 1.
  for (int n = 0; n < 32; n++) square = make_raw_op(Op::FMul, Ty::F32, {square, square});
  EXPECT_THROW(real.of(square), Refusal);
}

// t = t * x + 0.5, 3900 times: step k has k + 1 terms, and keeping them all took a gigabyte.
TEST(Expressions, RealNormalFormsAreLimited) {
  Context context;
  const Activate activate(&context);
  const E x = make_load(symbol(new_symbol(SymbolKind::Base, "p")), Ty::F32), half = make_float(0.5, Ty::F32);
  E t = x;
  for (int n = 0; n < 3900; n++) t = make_raw_op(Op::FAdd, Ty::F32, {make_raw_op(Op::FMul, Ty::F32, {t, x}), half});
  Real real;
  EXPECT_THROW(real.of(t), Refusal);
}

// A refusal in the middle of anything leaves the conditions as they were.
TEST(Expressions, ConditionsSurviveRefusals) {
  Context context;
  const Activate activate(&context);
  const Poly i = symbol(new_symbol(SymbolKind::Free, "i", 0, 1 << 20));
  const Assume outer({make_ge0(constant(1000) - i)});
  try {
    const Assume inner({make_ge0(constant(500) - i)});
    const Unconditional everywhere;
    EXPECT_TRUE(ctx->path.empty());
    throw Refusal("for the test");
  } catch (const Refusal&) {}
  ASSERT_EQ(ctx->path.size(), 1u);
  EXPECT_NE(ctx->path[0], nullptr);
  EXPECT_EQ(int64_t(range(i).hi), 1000);
}

// Walks that cannot remember where they have been, because they compare two expressions, are limited.
TEST(Expressions, EveryWalkEnds) {
  Context context;
  const Activate activate(&context);
  EXPECT_THROW(for (;;) count_visit(), Refusal);
}
