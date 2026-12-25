#include <algorithm>
#include <numeric>
#include <random>
#include <vector>

#include "ghostwarp/prim.h"
#include "support/gw_test.h"

using namespace gw::prim;

TEST(PrimContract, SortPairsIsStable) {
  std::mt19937 rng(7);
  const size_t n = 100003;
  std::vector<uint32_t> k(n), v(n), tk(n), tv(n), order(n);
  for (auto& x : k) x = rng() % 1000;
  std::iota(v.begin(), v.end(), 0u);
  order = v;
  std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return k[a] < k[b]; });
  std::vector<char> scratch(sort_scratch(n, 4, 4));
  const gwResult r = sort_pairs(Ctx{scratch.data(), scratch.size(), 0}, k.data(), v.data(), tk.data(), tv.data(), n, 0, 32, false);
  GW_SKIP_IF_STUB(r);
  ASSERT_EQ(r, GW_OK);
  EXPECT_TRUE(std::is_sorted(k.begin(), k.end()));
  EXPECT_EQ(v, order);
}
TEST(PrimContract, ScanAndReduceAgree) {
  std::vector<uint64_t> x(70001), y(70001);
  std::iota(x.begin(), x.end(), 1ull);
  std::vector<char> scratch(scan_scratch<uint64_t>(x.size()));
  const Ctx c{scratch.data(), scratch.size(), 0};
  const gwResult r = scan(c, x.data(), y.data(), x.size(), Op::Add, uint64_t(10), false);
  GW_SKIP_IF_STUB(r);
  ASSERT_EQ(r, GW_OK);
  uint64_t sum;
  ASSERT_EQ(reduce(c, x.data(), x.size(), Op::Add, uint64_t(10), &sum), GW_OK);
  EXPECT_EQ(sum, 10 + 70001ull * 70002 / 2);
  EXPECT_EQ(y.back(), sum);
  EXPECT_EQ(y[0], 11u);
}
