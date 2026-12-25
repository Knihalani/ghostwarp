// The samples do what samples.h says.
#include <mutex>
#include <numeric>
#include <set>

#include "support/gw_test.h"
#include "support/reference.h"
#include "support/samples.h"

TEST(Samples, Saxpy) {
  for (uint32_t block : {1u, 7u, 32u}) {
    gwt::Saxpy s(3, block + 4);
    gwt::run_reference(gwt::kSaxpyIR, gwt::saxpy_info(), s.launch);
    s.expect_done();
  }
}
TEST(Samples, BlockSum) {
  std::vector<int32_t> in(4 * 32), out(4, -1);
  std::iota(in.begin(), in.end(), 1);
  gwt::Call call(4, 32, 256);
  call.with(out.data(), static_cast<const int32_t*>(in.data()));
  gwt::run_reference(gwt::kBlockSumIR, gwt::blocksum_info(), call.launch);
  for (int b = 0; b < 4; b++) EXPECT_EQ(out[b], std::accumulate(in.begin() + 32 * b, in.begin() + 32 * (b + 1), 0));
}
TEST(Samples, Affine) {
  const float coef[2] = {2.5f, -0.75f};
  std::vector<float> x(40, 3.0f), y(40, 9.0f);
  struct { const float* x; float* y; int32_t n, pad; } p{x.data(), y.data(), 37, 0};
  gwt::Call call(5, 8);
  call.with(p);
  const gwt::Symbol symbols[] = {{"coef", coef}};
  gwt::run_reference(gwt::kAffineIR, gwt::affine_info(), call.launch, symbols);
  for (int i = 0; i < 40; i++) EXPECT_EQ(y[i], i < 37 ? 6.75f : 9.0f) << i;

  const gw::KernelInfo info = gwt::affine_info();
  const gw::Range globals[] = {{uintptr_t(coef), uintptr_t(coef + 2)}};
  uint64_t slots[5];
  ASSERT_EQ(info.slots.size(), 5u);
  gw::load_slots(info, call.params, globals, slots);
  EXPECT_EQ(slots[0], uintptr_t(x.data()));
  EXPECT_EQ(slots[2], 37u);
  EXPECT_EQ(slots[4], 0xbf400000u);
}
TEST(Samples, Tell) {
  static std::mutex mu;
  static std::multiset<int32_t> heard;
  const auto print = +[](const char*, const int32_t* args) {
    std::lock_guard lock(mu);
    EXPECT_EQ(args[1], 77);
    heard.insert(args[0]);
    return 2;
  };
  const char format[8] = "";
  const gwt::Symbol symbols[] = {{"tell_format", format}, {"gw_rt_vprintf", reinterpret_cast<const void*>(print)}};
  gwt::Call call(2, 9);
  call.with(int32_t(77));
  gwt::run_reference(gwt::kTellIR, gwt::tell_info(), call.launch, symbols);
  EXPECT_EQ(heard, (std::multiset<int32_t>{0, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17}));
}
TEST(Samples, Locked) {
  int32_t lock = 0, count = 5;
  gwt::Call call(3, 32);
  call.with(&lock, &count);
  gwt::run_reference(gwt::kLockedIR, gwt::locked_info(), call.launch);
  EXPECT_EQ(count, 5 + 96);
  EXPECT_EQ(lock, 0);
}
