#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#include "ghostwarp/ghostwarp.hpp"
#include "support/gw_test.h"
#include "support/samples.h"

TEST(ApiContract, ErrorsHaveNamesAndDetails) {
  EXPECT_STREQ(gwErrorName(GW_ERROR_INVALID_PTX), "GW_ERROR_INVALID_PTX");
  EXPECT_STREQ(gwErrorString(gwResult(12345)), "unrecognised error code");
  EXPECT_EQ(gwModuleLoadData(nullptr, nullptr, 0, nullptr), GW_ERROR_INVALID_VALUE);
  char buf[8];
  EXPECT_GT(gwGetLastErrorDetail(buf, sizeof buf), 7u);
  EXPECT_EQ(std::strlen(buf), 7u);
}
TEST(ApiContract, ParallelForCoversTheRange) {
  std::vector<std::atomic<int>> hit(12345);
  EXPECT_EQ(gwParallelFor(12345, 100, [](void* c, int64_t b, int64_t e, int) { for (; b < e; b++) (*static_cast<std::vector<std::atomic<int>>*>(c))[size_t(b)]++; }, &hit), GW_OK);
  for (auto& h : hit) ASSERT_EQ(h.load(), 1);
}
TEST(ApiContract, UnknownStubAndPasses) {
  int stub;
  void* args[1] = {nullptr};
  EXPECT_EQ(gwLaunchStub(&stub, {1, 1, 1}, {1, 1, 1}, 0, args, nullptr), GW_ERROR_INVALID_DEVICE_FUNCTION);
  ASSERT_NE(gwPassName(0), nullptr);
  EXPECT_EQ(gwPassName(31), nullptr);
}
TEST(ApiContract, CodeRunByTheEngineCannotCallBack) {
  std::atomic<int> refused{0};
  EXPECT_EQ(gwParallelFor(1, 1, [](void* c, int64_t, int64_t, int) {
    gwStream s = nullptr;
    int x = 0;
    auto& n = *static_cast<std::atomic<int>*>(c);
    n += gwDeviceSync() == GW_ERROR_NOT_PERMITTED;
    n += gwStreamCreate(&s) == GW_ERROR_NOT_PERMITTED;
    n += gwMemset(&x, 1, 4, 1, nullptr) == GW_ERROR_NOT_PERMITTED;
    n += gwPeekError() == GW_OK;
  }, &refused), GW_OK);
  EXPECT_EQ(refused.load(), 4);
}
TEST(ApiContract, RegistrationIsCounted) {
  std::vector<char> memory(100);
  EXPECT_EQ(gwMemRegister(memory.data(), 100), GW_OK);
  void* base = nullptr;
  size_t bytes = 0;
  EXPECT_EQ(gwMemGetRange(memory.data() + 50, &base, &bytes), GW_OK);
  EXPECT_EQ(base, memory.data()); EXPECT_EQ(bytes, 100u);
  const gwResult r = gwMemUnregister(memory.data());
  GW_SKIP_IF_STUB(r);
  EXPECT_EQ(r, GW_OK);
  EXPECT_EQ(gwMemGetRange(memory.data(), &base, &bytes), GW_ERROR_INVALID_VALUE);
}
TEST(ApiContract, SaxpyEndToEnd) {
  gwModule raw;
  const gwResult r = gwModuleLoadData(&raw, gwt::kSaxpyPtx.data(), gwt::kSaxpyPtx.size(), nullptr);
  GW_SKIP_IF_STUB(r);
  ASSERT_EQ(r, GW_OK);
  gwModuleUnload(raw);
  gwt::Saxpy s(8, 32);
  ghostwarp::Module m(gwt::kSaxpyPtx);
  ghostwarp::Buffer<float> x(s.x), y(s.y0);
  const gwResult c = gwPeekError();
  GW_SKIP_IF_STUB(c);
  m.kernel("saxpy")({8, 1, 1}, {32, 1, 1}, s.params.n, y, x, s.params.a);
  s.y = y.host();
  s.expect_done();
}
