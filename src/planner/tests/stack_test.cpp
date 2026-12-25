// The planner with everything below it: PTX kernels, their real footprints and code, programs run with and without each pass.
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

#include "base/cpu.h"
#include "base/env.h"
#include "jit/engine.h"
#include "runtime/trace.h"
#include "test_programs.h"

using namespace gw;
using namespace gwpt;

namespace {

struct Only {                                // turns on exactly these passes
  explicit Only(std::vector<std::string> names) {
    for (const auto& p : planner::list_passes()) {
      before.push_back({p.name, p.enabled});
      planner::set_pass_enabled(p.name, std::find(names.begin(), names.end(), p.name) != names.end());
    }
  }
  ~Only() { for (auto& [n, on] : before) planner::set_pass_enabled(n, on); }
  std::vector<std::pair<std::string, bool>> before;
};
struct Checked {
  explicit Checked(uint32_t n) : old(config().check) { config_for_tests().check = n; }
  ~Checked() { config_for_tests().check = old; }
  uint32_t old;
};
uint64_t counter(const char* name) {
  uint64_t v = 0;
  rt::counter_find(name, &v);
  return v;
}

// A packed parameter block.
struct Params {
  template <class... A> explicit Params(const A&... a) { (push(a), ...); }
  alignas(64) char bytes[128] = {};
  size_t size = 0;

 private:
  template <class T> void push(const T& v) {
    size = (size + alignof(T) - 1) / alignof(T) * alignof(T);
    std::memcpy(bytes + size, &v, sizeof v);
    size += sizeof v;
  }
};

class Kernels {
 public:
  explicit Kernels(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    const std::string text = s.str();
    const std::string_view images[] = {text};
    auto p = jit::Program::load(images, {});
    if (p.ok()) program_ = *p;
    else ADD_FAILURE() << path << ": " << p.error().detail;
  }
  jit::LaunchPlan* plan(const char* name, Dim3 grid, Dim3 block) {
    auto k = program_->kernel(name);
    if (!k.ok()) { ADD_FAILURE() << name << ": " << k.error().detail; return nullptr; }
    auto p = (*k)->plan(grid, block, 0, 0);
    if (!p.ok()) { ADD_FAILURE() << name << ": " << p.error().detail; return nullptr; }
    return *p;
  }

 private:
  std::shared_ptr<jit::Program> program_;
};

// The same arrays twice: one for each way to run a program.
struct Arrays {
  Arrays(size_t count, size_t cells, uint32_t seed) : cells(cells) {
    std::mt19937 rng(seed);
    for (size_t i = 0; i < count; i++) {
      for (auto& side : at) side.push_back(static_cast<float*>(rt::arena_alloc(cells * 4)));
      for (size_t c = 0; c < cells; c++) at[0][i][c] = float(int(rng() % 2000) - 1000) / 64.0f;
      std::memcpy(at[1][i], at[0][i], cells * 4);
    }
  }
  ~Arrays() { for (auto& side : at) for (float* p : side) rt::arena_free(p); }
  void expect_equal() const {
    for (size_t i = 0; i < at[0].size(); i++) {
      for (size_t c = 0; c < cells; c++) {
        ASSERT_EQ(std::memcmp(at[0][i] + c, at[1][i] + c, 4), 0) << "array " << i << " cell " << c << ": " << at[1][i][c] << " instead of " << at[0][i][c];
      }
    }
  }
  size_t cells;
  std::vector<float*> at[2];
};

void drain(TestLog& log, std::vector<std::string> passes) {
  Only only(std::move(passes));
  run(log);
  ASSERT_EQ(log.fault(), 0u);
}

bool footprints_exist(const jit::LaunchPlan* p) { return p && p->summary && p->summary->footprint.known; }

const std::vector<std::vector<std::string>> kPassSets = {
    {"elide"}, {"elide-repeats"}, {"time-tile"}, {"loops"}, {"fuse"}, {"place"}, {"elide", "elide-repeats", "lift", "time-tile", "loops", "fuse", "place"}};

class RealKernels : public ::testing::TestWithParam<size_t> {};

}  // namespace

TEST_P(RealKernels, GiveTheSameMemoryWithAndWithoutPasses) {
  Kernels k(GW_PLANNER_KERNELS "/vectors.ptx");
  constexpr int kNx = 48, kNy = 32, n = kNx * kNy;
  const Dim3 line_grid(n / 64), line_block(64), plane_grid(kNx / 16, kNy / 8), plane_block(16, 8);
  std::map<std::string, jit::LaunchPlan*> plans;
  for (const char* name : {"fill", "axpby", "scale", "keep_above", "gather", "first_of_block"}) plans[name] = k.plan(name, line_grid, line_block);
  plans["blur"] = k.plan("blur", plane_grid, plane_block);
  for (auto& [name, p] : plans) ASSERT_NE(p, nullptr);
  if (!footprints_exist(plans["axpby"])) GTEST_SKIP() << "module analysis has no footprints yet";

  Checked checked(1);
  std::mt19937 rng(uint32_t(7 + GetParam()));
  for (int round = 0; round < 25; round++) {
    Arrays m(5, n, uint32_t(round));
    TestLog plain, passes;
    TestLog* logs[2] = {&plain, &passes};
    const int steps = 3 + int(rng() % 16);
    // A short pattern that repeats, as real programs do: that is what the passes learn from.
    const uint32_t pattern = rng(), period = 1 + rng() % 5;
    for (int s = 0; s < steps; s++) {
      std::mt19937 step(pattern + uint32_t(s) % period);
      const uint32_t what = step() % 8;
      const size_t a = step() % 5, b = step() % 5, c = step() % 5;
      const float f = float(int(step() % 5)) * 0.5f - 1.0f;
      for (int side = 0; side < 2; side++) {
        const auto& at = m.at[side];
        const auto go = [&](const char* name, const Params& p) { logs[side]->launch(plans[name], name[0] == 'b' ? plane_grid : line_grid, p.bytes, p.size); };
        switch (what) {
          case 0: go("fill", Params(at[a], f, n)); break;
          case 1: case 2: go("axpby", Params(f, at[a], 0.75f, at[b], at[c], n)); break;
          case 3: go("scale", Params(at[a], f, uint64_t(n))); break;
          case 4: go("keep_above", Params(at[a], at[b], f, n)); break;
          case 5: if (a != b && b != c) go("gather", Params(at[a], at[c], at[b], n)); break;
          case 6: if (a != b) go("blur", Params(at[a], at[b], kNx, kNy)); break;
          case 7: if (a != b) go("first_of_block", Params(at[a], at[b])); break;
        }
      }
    }
    ASSERT_NO_FATAL_FAILURE(drain(plain, {}));
    ASSERT_NO_FATAL_FAILURE(drain(passes, kPassSets[GetParam()]));
    ASSERT_NO_FATAL_FAILURE(m.expect_equal()) << "round " << round;
  }
}
INSTANTIATE_TEST_SUITE_P(PassSets, RealKernels, ::testing::Range(size_t(0), kPassSets.size()));

TEST(Stack, AnUnmodifiedJacobiReachesTheVectorTiles) {
  Kernels k(GW_TIMETILE_KERNELS "/stencils_O3.ptx");
  constexpr int kNx = 160, kNy = 72;
  const Dim3 grid(kNx / 16, kNy / 8), block(16, 8);
  jit::LaunchPlan* plan = k.plan("jacobi", grid, block);
  ASSERT_NE(plan, nullptr);
  if (!footprints_exist(plan)) GTEST_SKIP() << "module analysis has no footprints yet";
  if (isa() < Isa::Avx512Base) GTEST_SKIP() << "needs AVX-512";
  Arrays m(2, size_t(kNx) * kNy, 5);
  // The first time around the code is compiled in the background, afterwards it is used.
  const uint64_t before = counter("timetile.vector_launches");
  for (int round = 0; round < 3; round++) {
    TestLog plain, passes;
    for (int side = 0; side < 2; side++) {
      TestLog& log = side ? passes : plain;
      for (int t = 0; t < 36; t++) {
        const Params p(m.at[side][size_t(t & 1)], m.at[side][size_t(1 - (t & 1))], kNx, kNy);
        log.launch(plan, grid, p.bytes, p.size);
      }
    }
    ASSERT_NO_FATAL_FAILURE(drain(plain, {}));
    ASSERT_NO_FATAL_FAILURE(drain(passes, {"time-tile"}));
    ASSERT_NO_FATAL_FAILURE(m.expect_equal()) << "round " << round;
    jit::Engine::get().wait_idle();
  }
  EXPECT_GE(counter("timetile.vector_launches") - before, 34u) << "the pass did not use them";
}
