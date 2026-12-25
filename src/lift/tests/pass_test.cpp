// The lift pass inside the engine: PTX goes in through the C API, and the pass has to replace the launches it understands and leave the others alone.
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>

#include "ghostwarp/ghostwarp.hpp"
#include "planner/planner.h"
#include "support/gw_test.h"

namespace {

using ghostwarp::Buffer;

struct Float2 { float x, y; };

template <class T> std::vector<T> random_values(size_t n, uint32_t seed) {
  std::mt19937 rng(seed);
  std::vector<T> v(n);
  if constexpr (std::is_same_v<T, float>) for (float& x : v) x = std::uniform_real_distribution<float>(-1, 1)(rng);
  else for (T& x : v) x = T(rng());
  return v;
}

class LiftPass : public testing::Test {
 protected:
  void SetUp() override {
    std::ifstream in(LIFT_CORPUS "/../programs.ptx");
    std::stringstream text;
    text << in.rdbuf();
    ASSERT_FALSE(text.str().empty());
    gwModule probe;
    const gwResult r = gwModuleLoadData(&probe, text.str().data(), text.str().size() + 1, nullptr);
    GW_SKIP_IF_STUB(r);
    ASSERT_EQ(r, GW_OK) << gwErrorName(r);
    gwModuleUnload(probe);
    module_.emplace(text.str());
    gwEnableReports(1);
    for (uint32_t i = 0; gwPassName(i); i++)
      if (!std::strcmp(gwPassName(i), "lift")) bit_ = 1u << i;
    ASSERT_NE(bit_, 0u);
  }
  void TearDown() override {
    gwDeviceSync();
    gw::planner::set_pass_enabled("lift", true);
  }
  // Runs `launch` with the pass on or off and says whether it was replaced. That the pass took part is not enough: it also runs launches that turn out to be nothing it
  // knows.
  template <class F> bool runs_lifted(bool enabled, F&& launch) {
    gwQuiesce();
    gwDeviceSync();
    gw::planner::set_pass_enabled("lift", enabled);
    launch();
    EXPECT_EQ(gwDeviceSync(), GW_OK);
    gwLaunchReport report{};
    report.struct_size = sizeof report;
    EXPECT_EQ(gwGetLaunchReport(nullptr, &report), GW_OK);
    const bool lifted = !std::strcmp(report.backend, "lifted");
    EXPECT_TRUE(!lifted || (report.passes & bit_));
    return lifted;
  }
  // Later launches of one signature: the first one may still run as it was written while a background thread looks at it.
  template <class F> bool settles_lifted(F&& launch) {
    for (int i = 0; i < 3; i++)
      if (runs_lifted(true, launch)) return true;
    return false;
  }
  std::optional<ghostwarp::Module> module_;
  uint32_t bit_ = 0;
};

TEST_F(LiftPass, ProductIsReplacedAndExact) {
  const int n = 256;
  const Buffer<float> a(random_values<float>(size_t(n * n), 1)), b(random_values<float>(size_t(n * n), 2)), plain(size_t(n * n)), lifted(size_t(n * n));
  const auto launch = [&](const Buffer<float>& c) { return [&, n] { module_->kernel("product")({16, 16, 1}, {16, 16, 1}, a, b, c, n); }; };
  EXPECT_FALSE(runs_lifted(false, launch(plain)));
  EXPECT_TRUE(settles_lifted(launch(lifted)));
  EXPECT_EQ(plain.host(), lifted.host());

  // The same shape on other buffers needs no new analysis. Written over its own input, it is not a product any more.
  const Buffer<float> other(random_values<float>(size_t(n * n), 3)), again(random_values<float>(size_t(n * n), 3));
  EXPECT_TRUE(runs_lifted(true, [&] { module_->kernel("product")({16, 16, 1}, {16, 16, 1}, other, b, lifted, n); }));
  runs_lifted(false, [&] { module_->kernel("product")({16, 16, 1}, {16, 16, 1}, other, b, plain, n); });
  EXPECT_EQ(plain.host(), lifted.host());
  EXPECT_FALSE(runs_lifted(true, [&] { module_->kernel("product")({16, 16, 1}, {16, 16, 1}, other, b, other, n); }));
}

// The runtime records launches that repeat as a loop. The pass has to look into it.
TEST_F(LiftPass, LoopsOfProductsAreReplaced) {
  const int n = 192;
  const Buffer<float> a(random_values<float>(size_t(n * n), 1)), b(random_values<float>(size_t(n * n), 2)), plain(size_t(n * n)), lifted(size_t(n * n));
  const auto launches = [&](const Buffer<float>& c) {
    return [&, n] { for (int i = 0; i < 50; i++) module_->kernel("product")({12, 12, 1}, {16, 16, 1}, a, b, c, n); };
  };
  runs_lifted(false, launches(plain));
  EXPECT_TRUE(settles_lifted(launches(lifted)));
  EXPECT_EQ(plain.host(), lifted.host());
}

TEST_F(LiftPass, NearMissIsLeftAlone) {
  const int n = 192;
  const Buffer<float> a(random_values<float>(size_t(n * n), 1)), b(random_values<float>(size_t(n * n), 2)), plain(size_t(n * n)), other(size_t(n * n));
  const auto launch = [&](const Buffer<float>& c) { return [&, n] { module_->kernel("product_without_diagonal")({12, 12, 1}, {16, 16, 1}, a, b, c, n); }; };
  runs_lifted(false, launch(plain));
  EXPECT_FALSE(settles_lifted(launch(other)));
  EXPECT_EQ(plain.host(), other.host());
}

TEST_F(LiftPass, HistogramIsReplacedAndExact) {
  const int n = 3000000;
  const Buffer<unsigned char> data(random_values<unsigned char>(size_t(n), 5));
  Buffer<int> plain(std::vector<int>(256, 7)), lifted(std::vector<int>(256, 7));
  runs_lifted(false, [&] { module_->kernel("histogram")({uint32_t(n + 255) / 256, 1, 1}, {256, 1, 1}, data, plain, n); });
  std::vector<int> expected = plain.host();
  EXPECT_TRUE(settles_lifted([&] {
    lifted.upload(std::vector<int>(256, 7).data());
    module_->kernel("histogram")({uint32_t(n + 255) / 256, 1, 1}, {256, 1, 1}, data, lifted, n);
  }));
  EXPECT_EQ(lifted.host(), expected);
}

// A program that waits after every launch, without reports, which would send every launch through the planner anyway.
TEST_F(LiftPass, LaunchesWithoutNeighboursAreReplaced) {
  gwEnableReports(0);
  const auto skipped = [] {
    uint64_t v = 0;
    EXPECT_EQ(gwCounterGet("threads.skipped", &v), GW_OK);
    return v;
  };
  const int n = 3000000, blocks = (n + 255) / 256;
  const std::vector<unsigned char> bytes = random_values<unsigned char>(size_t(n), 5);
  const Buffer<unsigned char> data(bytes);
  Buffer<int> bins(std::vector<int>(256, 0));
  gwDeviceSync();
  int launches = 0, replaced = 0;
  for (; launches < 12; launches++) {
    const uint64_t before = skipped();
    module_->kernel("histogram")({uint32_t(blocks), 1, 1}, {256, 1, 1}, data, bins, n);
    ASSERT_EQ(gwDeviceSync(), GW_OK);
    replaced = skipped() - before == uint64_t(blocks) * 256 ? replaced + 1 : 0;
    if (launches < 3) gwQuiesce();               // a background thread analyses the kernel, meanwhile launches run as written
  }
  EXPECT_GE(replaced, 6);
  std::vector<int> expected(256, 0);
  for (unsigned char b : bytes) expected[b] += launches;
  EXPECT_EQ(bins.host(), expected);
}

TEST_F(LiftPass, FourierNeedsPermission) {
  const int n = 3000;
  const std::vector<float> values = random_values<float>(size_t(2 * n), 9);
  std::vector<Float2> input(static_cast<size_t>(n));
  std::memcpy(input.data(), values.data(), size_t(n) * sizeof(Float2));
  const Buffer<Float2> x(input), plain(input.size()), lifted(input.size());
  const auto launch = [&](const Buffer<Float2>& y) { return [&, n] { module_->kernel("fourier")({24, 1, 1}, {128, 1, 1}, x, y, n); }; };
  runs_lifted(false, launch(plain));
  EXPECT_FALSE(settles_lifted(launch(lifted)));
  ASSERT_EQ(gwFunctionSetContract(module_->kernel("fourier").handle(), GW_CONTRACT_SPECTRAL), GW_OK);
  EXPECT_TRUE(settles_lifted(launch(lifted)));
  const std::vector<Float2> p = plain.host(), q = lifted.host();
  double largest = 0, error = 0;
  for (size_t i = 0; i < p.size(); i++) {
    largest = std::max(largest, double(std::hypot(p[i].x, p[i].y)));
    error = std::max(error, double(std::hypot(p[i].x - q[i].x, p[i].y - q[i].y)));
  }
  EXPECT_LT(error, 2e-4 * largest);
}

// Not part of the suite: tools/cpu-lock exclusive build/release/tests/test_lift_pass --gtest_also_run_disabled_tests --gtest_filter='*Speed*'
TEST_F(LiftPass, DISABLED_Speed) {
  const auto compare = [&](const char* what, int plain_runs, const auto& launch) {
    double best[2] = {1e30, 1e30};
    bool lifted = false;
    for (const bool enabled : {false, true})
      for (int i = 0; i < (enabled ? 20 : plain_runs); i++) {
        gwQuiesce();
        gw::planner::set_pass_enabled("lift", enabled);
        const auto start = std::chrono::steady_clock::now();
        launch();
        EXPECT_EQ(gwDeviceSync(), GW_OK);
        best[enabled] = std::min(best[enabled], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        gwLaunchReport report{};
        report.struct_size = sizeof report;
        if (enabled && gwGetLaunchReport(nullptr, &report) == GW_OK) lifted |= !std::strcmp(report.backend, "lifted");
      }
    std::printf("%s: as submitted %.3f ms, with lifting %.3f ms%s\n", what, best[0], best[1], lifted ? "" : " (not replaced)");
  };
  {
    const int n = 512;
    const Buffer<float> a(random_values<float>(size_t(n * n), 1)), b(random_values<float>(size_t(n * n), 2)), c(size_t(n * n));
    compare("matrix product, n = 512", 4, [&] { module_->kernel("product")({32, 32, 1}, {16, 16, 1}, a, b, c, n); });
  }
  {
    const int n = 8192;
    const Buffer<float> x(random_values<float>(size_t(2 * n), 3)), y(size_t(2 * n));
    ASSERT_EQ(gwFunctionSetContract(module_->kernel("fourier").handle(), GW_CONTRACT_SPECTRAL), GW_OK);
    compare("Fourier sum, n = 8192", 3, [&] {
      module_->kernel("fourier")({64, 1, 1}, {128, 1, 1}, reinterpret_cast<Float2*>(x.data()), reinterpret_cast<Float2*>(y.data()), n);
    });
  }
  {
    const int n = 1 << 24;
    const Buffer<unsigned char> data(random_values<unsigned char>(size_t(n), 5));
    const Buffer<int> counts(std::vector<int>(256, 0));
    compare("histogram of 2^24 bytes", 5, [&] { module_->kernel("histogram")({uint32_t(n) / 256, 1, 1}, {256, 1, 1}, data, counts, n); });
  }
}

}  // namespace
