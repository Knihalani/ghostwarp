// Sorting networks: the proof for one launch, the rule that a sequence of steps sorts, and the replacement of whole networks inside the engine.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
#include <sstream>

#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "ghostwarp/ghostwarp.hpp"
#include "jit/engine.h"
#include "lift/lift_with_slots.h"
#include "planner/planner.h"
#include "support/gw_test.h"

using namespace gw;
using ghostwarp::Buffer;
using lift::SortStep;

namespace {

std::string ptx_text() {
  std::ifstream in(LIFT_CORPUS "/../sort.ptx");
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

// What sort_step.h says that a step does.
template <class K> void apply(const SortStep& s, std::vector<K>& keys) {
  const size_t h = size_t(1) << s.distance;
  for (size_t p = 0; p < size_t(1) << s.log_n; p++) {
    if (p & h) continue;
    const size_t q = s.mirrored ? p ^ (2 * h - 1) : p + h;
    const bool down = s.down[(p >> s.selector) & 1];
    if (down ? keys[p] < keys[q] : keys[q] < keys[p]) std::swap(keys[p], keys[q]);
  }
}

// ---- sequences ------------------------------------------------------------------------------------------------------------------------------------

// The 0-1 principle: a network of comparisons sorts everything if it sorts all sequences of zeros and ones.
bool sorts_zeros_and_ones(const std::vector<SortStep>& steps, int log_n, bool descending) {
  const size_t n = size_t(1) << log_n;
  for (uint32_t bits = 0; bits < uint32_t(1) << n; bits++) {
    std::vector<int> keys(n);
    for (size_t i = 0; i < n; i++) keys[i] = (bits >> i) & 1;
    for (const SortStep& s : steps) apply(s, keys);
    if (descending) std::reverse(keys.begin(), keys.end());
    if (!std::is_sorted(keys.begin(), keys.end())) return false;
  }
  return true;
}

TEST(SortSequence, AcceptsOnlyWhatSorts) {
  std::mt19937 rng(7);
  int accepted = 0, mirrored = 0, descending = 0;
  for (int round = 0; round < 20000; round++) {
    // A random walk that prefers steps which continue the sequence: tries steps until one fits, as long as the sequence is not complete.
    const int log_n = 1 + int(rng() % 4);
    lift::SortSequence sequence;
    std::vector<SortStep> steps;
    for (int tries = 0; tries < 400 && !sequence.sorted(); tries++) {
      SortStep s;
      s.log_n = log_n;
      s.distance = int(rng() % uint32_t(log_n));
      s.mirrored = s.distance > 0 && rng() % 2;
      s.selector = s.distance + 1 + int(rng() % uint32_t(log_n - s.distance));
      s.down[0] = rng() % 2;
      s.down[1] = s.selector == log_n ? s.down[0] : rng() % 2;
      const lift::SortSequence before = sequence;
      if (sequence.add(s)) steps.push_back(s);
      else sequence = before;
    }
    if (!sequence.sorted()) continue;
    accepted++;
    mirrored += std::any_of(steps.begin(), steps.end(), [](const SortStep& s) { return s.mirrored; });
    descending += sequence.descending();
    ASSERT_EQ(steps.size(), size_t(log_n * (log_n + 1) / 2));
    if (log_n < 4 || accepted % 64 == 0) ASSERT_TRUE(sorts_zeros_and_ones(steps, log_n, sequence.descending())) << "round " << round;
  }
  EXPECT_GT(accepted, 5000);
  EXPECT_GT(mirrored, 1000);
  EXPECT_GT(descending, 1000);
}

// ---- one launch -----------------------------------------------------------------------------------------------------------------------------------

struct Launched {
  const char* kernel;
  uint32_t threads;
  int first, second;
};

class SortKernels : public testing::Test {
 protected:
  void SetUp() override {
    text_ = ptx_text();
    ASSERT_FALSE(text_.empty());
    gwModule probe;
    const gwResult r = gwModuleLoadData(&probe, text_.data(), text_.size() + 1, nullptr);
    GW_SKIP_IF_STUB(r);
    ASSERT_EQ(r, GW_OK) << gwErrorName(r);
    gwModuleUnload(probe);
    module_.emplace(text_);
    const std::string_view image = text_;
    auto program = jit::Program::load(std::span(&image, 1), {});
    ASSERT_TRUE(program) << program.error().detail;
    program_ = *program;
    gwEnableReports(1);
  }
  void TearDown() override {
    gwDeviceSync();
    planner::set_pass_enabled("lift", true);
  }
  lift::Reading read(const Launched& l, const void* keys) {
    auto kernel = program_->kernel(l.kernel);
    if (!kernel) return {{}, {}, kernel.error().detail};
    alignas(64) char params[64] = {};
    const auto address = reinterpret_cast<uint64_t>(keys);
    std::memcpy(params, &address, 8);
    std::memcpy(params + 8, &l.first, 4);
    std::memcpy(params + 12, &l.second, 4);
    GwLaunch launch{};
    launch.params = params;
    launch.grid[0] = l.threads / 64, launch.grid[1] = launch.grid[2] = 1;
    launch.block[0] = 64, launch.block[1] = launch.block[2] = 1;
    launch.nblocks = launch.grid[0];
    launch.threads_per_block = 64;
    uint64_t slots[16] = {};
    load_slots((*kernel)->info(), params, {}, slots);
    llvm::LLVMContext context;
    auto module = llvm::cantFail(llvm::parseBitcodeFile(llvm::MemoryBufferRef(*(*kernel)->bitcode(), l.kernel), context));
    return lift::read_launch(*module->getFunction((*kernel)->info().name), (*kernel)->info(), launch, slots, 0);
  }
  // Runs the launch as it is and compares with what the step says.
  template <class K> void check(const Launched& l, SortStep::Key key) {
    SCOPED_TRACE(std::string(l.kernel) + " " + std::to_string(l.first) + " " + std::to_string(l.second));
    const size_t n = l.threads * (std::string(l.kernel) == "pairs" ? 2 : 1);
    std::mt19937 rng(l.threads + uint32_t(l.first));
    std::vector<K> values(n);
    for (K& v : values) v = K(int32_t(rng()) >> (rng() % 32));  // many equal ones among them
    const Buffer<K> keys(values);
    const lift::Reading r = read(l, keys.data());
    ASSERT_TRUE(r.step) << r.why;
    EXPECT_EQ(r.step->key, key);
    ASSERT_EQ(size_t(1) << r.step->log_n, n);
    planner::set_pass_enabled("lift", false);
    launch(l, keys);
    ASSERT_EQ(gwDeviceSync(), GW_OK);
    apply(*r.step, values);
    EXPECT_EQ(keys.host(), values);
  }
  template <class K> void launch(const Launched& l, const Buffer<K>& keys) {
    module_->kernel(l.kernel)({l.threads / 64, 1, 1}, {64, 1, 1}, keys, l.first, l.second);
  }
  std::string text_;
  std::optional<ghostwarp::Module> module_;
  std::shared_ptr<jit::Program> program_;
};

TEST_F(SortKernels, StepsAreReadCorrectly) {
  for (int k = 2; k <= 1024; k *= 2)
    for (int j = k / 2; j > 0; j /= 2) {
      check<int>({"textbook", 1024, j, k}, SortStep::Key::I32);
      check<float>({"textbook_float", 1024, j, k}, SortStep::Key::F32);
    }
  for (int stage = 1; stage <= 8; stage++)
    for (int pass = 0; pass < stage; pass++) check<unsigned>({"pairs", 128, stage, pass}, SortStep::Key::U32);
  for (int h = 1; h < 1024; h *= 2) {
    check<long long>({"mirrored", 1024, 2 * h, 1024}, SortStep::Key::I64);
    check<long long>({"one_way", 1024, h, 1024}, SortStep::Key::I64);
  }
}

TEST_F(SortKernels, NearMissesAreNoSteps) {
  const Buffer<int> keys(std::vector<int>(4096, 1));
  for (const Launched& l : {Launched{"low_bytes", 1024, 4, 8}, {"loses_equals", 1024, 4, 8}, {"loses_keys", 1024, 4, 8}, {"skips_one", 1024, 4, 8}, {"odd_even", 1024, 1, 1024},
                            {"textbook", 1024, 5, 8},      // no power of two
                            {"textbook", 1024, 4, 2},      // direction by a digit below the distance
                            {"textbook", 1024, 4, 24},     // direction by two digits
                            {"textbook", 960, 4, 8},       // not all pairs
                            {"mirrored", 1024, 16, 1000}, {"one_way", 1024, 4, 1000}}) {
    const lift::Reading r = read(l, keys.data());
    EXPECT_FALSE(r.step) << l.kernel << " " << l.first << " " << l.second;
    EXPECT_FALSE(r.plan) << l.kernel;
    EXPECT_FALSE(r.why.empty()) << l.kernel;
  }
}

// ---- whole networks -------------------------------------------------------------------------------------------------------------------------------

class SortNetworks : public SortKernels {
 protected:
  template <class K> void network(const char* kernel, const Buffer<K>& keys, int n) {
    for (int k = 2; k <= n; k *= 2)
      for (int j = k / 2; j > 0; j /= 2) launch({kernel, uint32_t(n), j, k}, keys);
  }
  // Sorts `values` again and again until the lift pass takes part. Every result is checked.
  template <class K, class F> bool settles(const std::vector<K>& values, const std::vector<K>& expected, F&& sort, int rounds = 30) {
    planner::set_pass_enabled("lift", true);
    for (int i = 0; i < rounds; i++) {
      Buffer<K> keys(values);
      gwDeviceSync();
      sort(keys);
      EXPECT_EQ(gwDeviceSync(), GW_OK);
      const std::string backend = last_backend();
      EXPECT_EQ(std::memcmp(keys.host().data(), expected.data(), expected.size() * sizeof(K)), 0) << "round " << i;
      gwQuiesce();
      if (backend == "lifted" && ++lifted_ == 3) return true;  // the first one checks the network, the others replace it
    }
    return false;
  }
  static std::string last_backend() {
    gwLaunchReport report{};
    report.struct_size = sizeof report;
    return gwGetLaunchReport(nullptr, &report) == GW_OK ? report.backend : "";
  }
  template <class K> static std::vector<K> random_keys(int n, uint32_t seed) {
    std::mt19937 rng(seed);
    std::vector<K> v(static_cast<size_t>(n));
    for (K& x : v) x = K(int32_t(rng())) / K(3);
    return v;
  }
  int lifted_ = 0;
};
constexpr int kKeys = 1 << 16;

TEST_F(SortNetworks, Integers) {
  const std::vector<int> values = random_keys<int>(kKeys, 1);
  std::vector<int> expected = values;
  std::sort(expected.begin(), expected.end());
  EXPECT_TRUE(settles(values, expected, [&](const Buffer<int>& keys) { network("textbook", keys, kKeys); }));
}
// All 210 steps of a network are launches of their own kind, and it is replaced when the last one is understood. A limit on how many may wait for that at a time once
// made it take dozens of sorts.
TEST_F(SortNetworks, LargeNetworksAreReplacedSoon) {
  const int n = 1 << 20;
  const std::vector<int> values = random_keys<int>(n, 4);
  std::vector<int> expected = values;
  std::sort(expected.begin(), expected.end());
  std::string last;
  for (int i = 0; i < 6; i++) {
    const Buffer<int> keys(values);
    network("textbook", keys, n);
    ASSERT_EQ(gwDeviceSync(), GW_OK);
    last = last_backend();
    if (i < 4) gwQuiesce();
    EXPECT_EQ(keys.host(), expected);
  }
  EXPECT_EQ(last, "lifted");
}
TEST_F(SortNetworks, MirroredAndOneWay) {
  const std::vector<long long> values = random_keys<long long>(kKeys, 2);
  std::vector<long long> expected = values;
  std::sort(expected.begin(), expected.end());
  EXPECT_TRUE(settles(values, expected, [&](const Buffer<long long>& keys) {
    for (int k = 2; k <= kKeys; k *= 2) {
      launch({"mirrored", kKeys, k, kKeys}, keys);
      for (int h = k / 4; h > 0; h /= 2) launch({"one_way", kKeys, h, kKeys}, keys);
    }
  }));
}
// NaNs and the two zeros end up where the network puts them, not where a sort does.
TEST_F(SortNetworks, FloatsWithAmbiguousKeysRunAsSubmitted) {
  std::vector<float> values = random_keys<float>(kKeys, 3), expected = values;
  std::sort(expected.begin(), expected.end());
  EXPECT_TRUE(settles(values, expected, [&](const Buffer<float>& keys) { network("textbook_float", keys, kKeys); }));
  for (const float strange : {-0.0f, NAN}) {
    values[12345] = strange, values[54321] = 0.0f;
    planner::set_pass_enabled("lift", false);
    const Buffer<float> plain(values);
    network("textbook_float", plain, kKeys);
    ASSERT_EQ(gwDeviceSync(), GW_OK);
    planner::set_pass_enabled("lift", true);
    const Buffer<float> keys(values);
    network("textbook_float", keys, kKeys);
    ASSERT_EQ(gwDeviceSync(), GW_OK);
    EXPECT_EQ(std::memcmp(plain.host().data(), keys.host().data(), size_t(kKeys) * 4), 0);
  }
}
// The same steps, but somebody changes a key in the middle, or one step is missing.
TEST_F(SortNetworks, InterruptedNetworksAreNotReplaced) {
  const std::vector<int> values = random_keys<int>(kKeys, 4);
  std::vector<int> expected = values;
  std::sort(expected.begin(), expected.end());
  ASSERT_TRUE(settles(values, expected, [&](const Buffer<int>& keys) { network("textbook", keys, kKeys); }));
  for (const bool touches : {true, false}) {
    std::vector<int> results[2];
    for (const bool enabled : {false, true}) {
      planner::set_pass_enabled("lift", enabled);
      const Buffer<int> keys(values);
      for (int k = 2; k <= kKeys; k *= 2)
        for (int j = k / 2; j > 0; j /= 2) {
          const bool here = k == 1024 && j == 8;
          if (here && touches) launch({"touch", 64, 777, 1000000}, keys);
          if (!here || touches) launch({"textbook", kKeys, j, k}, keys);
        }
      ASSERT_EQ(gwDeviceSync(), GW_OK);
      results[enabled] = keys.host();
    }
    EXPECT_EQ(results[0], results[1]) << touches;
  }
}

// Not part of the suite: tools/cpu-lock exclusive build/release/tests/test_lift_pass --gtest_also_run_disabled_tests --gtest_filter='*Speed*'
TEST_F(SortNetworks, DISABLED_Speed) {
  constexpr int n = 1 << 20;
  const std::vector<int> values = random_keys<int>(n, 5);
  std::vector<int> expected = values;
  std::sort(expected.begin(), expected.end());
  Buffer<int> keys(values);
  const auto time_ms = [&] {
    keys.upload(values.data());
    gwQuiesce();
    const auto start = std::chrono::steady_clock::now();
    network("textbook", keys, n);
    EXPECT_EQ(gwDeviceSync(), GW_OK);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  };
  double best[2] = {1e30, 1e30};
  for (const bool enabled : {false, true}) {
    planner::set_pass_enabled("lift", enabled);
    for (int i = 0; i < (enabled ? 12 : 4); i++) best[enabled] = std::min(best[enabled], time_ms());
    EXPECT_EQ(keys.host(), expected);
  }
  std::printf("bitonic network, 2^20 int32 keys, 210 launches: as submitted %.2f ms, with lifting %.2f ms (%s)\n", best[0], best[1], last_backend().c_str());
}

}  // namespace
