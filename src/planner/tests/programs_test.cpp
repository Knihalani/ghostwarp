// Whole programs through the executor, compared with a model that runs the same steps one after the other on plain vectors.
#include <algorithm>
#include <random>

#include "base/env.h"
#include "planner/bulk.h"
#include "runtime/trace.h"
#include "test_programs.h"

using namespace gw;
using namespace gwpt;

namespace {

// Turns on exactly these passes for the life of the object.
struct Only {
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
  explicit Checked(uint32_t n = 1) : old(config().check) { config_for_tests().check = n; }
  ~Checked() { config_for_tests().check = old; }
  uint32_t old;
};
uint64_t counter(const char* name) {
  uint64_t v = 0;
  rt::counter_find(name, &v);
  return v;
}

// Device arrays and their model.
struct Memory {
  Memory(size_t arrays, size_t cells, uint32_t seed) : model(arrays, std::vector<float>(cells)) {
    std::mt19937 rng(seed);
    for (auto& m : model) {
      for (float& x : m) x = float(int(rng() % 2000) - 1000) / 64.0f;
      device.push_back(static_cast<float*>(rt::arena_alloc(cells * 4)));
      std::memcpy(device.back(), m.data(), cells * 4);
      freed.push_back(false);
    }
  }
  ~Memory() { for (size_t i = 0; i < device.size(); i++) if (rt::arena_range(uintptr_t(device[i])).lo == uintptr_t(device[i])) rt::arena_free(device[i]); }
  void expect_equal(const char* what) const {
    for (size_t i = 0; i < model.size(); i++) {
      if (freed[i]) continue;
      for (size_t c = 0; c < model[i].size(); c++) ASSERT_EQ(std::memcmp(&model[i][c], device[i] + c, 4), 0) << what << ": array " << i << " cell " << c << ": " << device[i][c]
                                                                                                              << " instead of " << model[i][c];
    }
  }
  std::vector<std::vector<float>> model;
  std::vector<float*> device;
  std::vector<bool> freed;
};

struct Machine {
  Memory& m;
  TestLog& log;
  void launch(TestPlan& p, int a, int b, int c, float s, size_t off_a = 0, size_t off_b = 0, uint32_t contract = 0) {
    auto at = [&](auto& v, int i, size_t off) { return i < 0 ? nullptr : &v[size_t(i)][off]; };
    log.launch(p, {at(m.device, a, off_a), at(m.device, b, off_b), at(m.device, c, 0), s, int32_t(p.nx), int32_t(p.ny)}, contract);
    p.run_reference({at(m.model, a, off_a), at(m.model, b, off_b), at(m.model, c, 0), s, int32_t(p.nx), int32_t(p.ny)});
  }
  // for r < reps: for i < iters: for each step: launch with arrays a, b moved by i * step cells
  struct Step { TestPlan* plan; int a, b, c; float s; int64_t step_a = 0, step_b = 0; };
  void loop(const std::vector<Step>& steps, uint64_t iters, uint64_t reps = 1) {
    auto args = [&](auto& v, const Step& k, int64_t i) {
      auto at = [&](int array, int64_t off) { return array < 0 ? nullptr : &v[size_t(array)][off]; };
      return Args{at(k.a, i * k.step_a), at(k.b, i * k.step_b), at(k.c, 0), k.s, int32_t(k.plan->nx), int32_t(k.plan->ny)};
    };
    std::vector<std::pair<TestPlan*, Args>> body;
    std::vector<Args> second;
    for (const Step& k : steps) {
      body.push_back({k.plan, args(m.device, k, 0)});
      second.push_back(iters > 1 ? args(m.device, k, 1) : args(m.device, k, 0));
    }
    log.loop(body, second, iters, reps);
    for (uint64_t r = 0; r < reps; r++) for (uint64_t i = 0; i < iters; i++) for (const Step& k : steps) k.plan->run_reference(args(m.model, k, int64_t(i)));
  }
  void copy(int dst, int src, size_t cells) {
    log.copy(m.device[size_t(dst)], m.device[size_t(src)], cells * 4);
    std::memmove(m.model[size_t(dst)].data(), m.model[size_t(src)].data(), cells * 4);
  }
  void set(int dst, uint32_t v, size_t cells) {
    log.set(m.device[size_t(dst)], v, cells);
    std::fill_n(reinterpret_cast<uint32_t*>(m.model[size_t(dst)].data()), cells, v);
  }
  void free(int i) {
    log.free(m.device[size_t(i)]);
    m.freed[size_t(i)] = true;
  }
};

const std::vector<std::vector<std::string>> kPassSets = {
    {}, {"elide"}, {"elide-repeats"}, {"time-tile"}, {"loops"}, {"fuse"}, {"place"}, {"elide", "elide-repeats", "lift", "time-tile", "loops", "fuse", "place"}};

}  // namespace

TEST(Bulk, CopiesAndFillsLikeTheLibcOnes) {
  std::mt19937 rng(3);
  const size_t big = planner::streaming_threshold() + 12345;
  for (size_t n : {size_t(0), size_t(1), size_t(63), size_t(4097), size_t(300001), big}) {
    std::vector<unsigned char> src(n + 64), got(n + 128), want(n + 128);
    for (auto& x : src) x = (unsigned char)rng();
    for (size_t shift : {size_t(0), size_t(5)}) {
      std::fill(got.begin(), got.end(), 7);
      std::fill(want.begin(), want.end(), 7);
      ASSERT_EQ(planner::bulk_copy(got.data() + shift, src.data() + 3, n), 0u);
      std::memcpy(want.data() + shift, src.data() + 3, n);
      ASSERT_EQ(got, want) << n;
      for (uint32_t bytes : {1u, 2u, 4u}) {
        const uint32_t v = uint32_t(rng());
        ASSERT_EQ(planner::bulk_set(got.data() + shift, v, bytes, n / bytes), 0u);
        for (size_t i = 0; i < n / bytes; i++) std::memcpy(want.data() + shift + i * bytes, &v, bytes);
        ASSERT_EQ(got, want) << n << " by " << bytes;
      }
    }
  }
  std::vector<int> a(1000), b;
  for (int i = 0; i < 1000; i++) a[size_t(i)] = i;
  b = a;
  ASSERT_EQ(planner::bulk_copy(a.data() + 10, a.data(), 3900), 0u);
  std::memmove(b.data() + 10, b.data(), 3900);
  EXPECT_EQ(a, b);
  ASSERT_EQ(planner::bulk_copy2d(a.data(), 40, b.data(), 80, 20, 7), 0u);
  for (int y = 0; y < 7; y++) for (int x = 0; x < 5; x++) EXPECT_EQ(a[size_t(y * 10 + x)], b[size_t(y * 20 + x)]);
}

TEST(Executor, RetiresInOrderAndRunsHostFunctionsBetween) {
  TestFootprints f;
  Memory m(3, 64, 1);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  Machine x{m, log};
  static float seen;
  seen = 0;
  x.launch(copy, 0, 1, -1, 2);
  log.host_fn([](void* p) { seen = *static_cast<float*>(p); }, m.device[1]);
  x.launch(copy, 1, 2, -1, 2);
  log.event(true);
  x.copy(0, 2, 64);
  run(log);
  EXPECT_EQ(seen, m.model[1][0]);
  EXPECT_EQ(log.head(), 5u);
  EXPECT_TRUE(std::is_sorted(log.retired.begin(), log.retired.end()));
  m.expect_equal("host function");
}

// Without passes nothing overtakes the operation that fails.
TEST(Executor, StopsAtAFaultButStillFrees) {
  TestFootprints f;
  Only no_passes({});
  Memory m(3, 64, 1);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);
  log.native([](void*) { return GW_ERROR_INVALID_VALUE; }, {{m.device[1], 256, GW_READ}});
  log.launch(copy, {m.device[1], m.device[0], nullptr, 5, 64, 1});     // must not run
  x.free(2);
  run(log);
  EXPECT_EQ(rt::fault_code(log.fault()), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(log.head(), log.tail());
  EXPECT_EQ(rt::arena_range(uintptr_t(m.device[2])).size(), 0u);
  m.expect_equal("fault");
  log.launch(copy, {m.device[1], m.device[0], nullptr, 5, 64, 1});     // nor anything later, until the error is reset
  run(log);
  EXPECT_EQ(log.head(), log.tail());
  m.expect_equal("after the fault");
}

// With passes, launches that do not depend on the failing operation may have run before it. What gwResetErrors() documents still holds: the error is sticky, everything
// retires, frees happen, and only buffers written by failed or skipped launches are unspecified (here array 0).
TEST(Executor, AFaultBesideAGroupKeepsItsPromises) {
  TestFootprints f;
  Memory m(4, 64, 1);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);
  log.native([](void*) { return GW_ERROR_INVALID_VALUE; }, {{m.device[1], 256, GW_READ}});
  log.launch(copy, {m.device[1], m.device[0], nullptr, 5, 64, 1});
  x.free(2);
  run(log);
  EXPECT_EQ(rt::fault_code(log.fault()), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(log.head(), log.tail());
  EXPECT_EQ(rt::arena_range(uintptr_t(m.device[2])).size(), 0u);
  m.freed[0] = true;                 // unspecified: not compared
  m.expect_equal("beside the fault");
  m.freed[0] = false;
}

TEST(Executor, CheckerCatchesAWrongAction) {
  struct Wrong final : planner::Action {
    explicit Wrong(const rt::LaunchOp& op) : op(op) {}
    planner::ActionInfo info() const override {
      planner::ActionInfo i;
      i.pass = "wrong";
      return i;
    }
    rt::Fault run(planner::ExecEnv& env) override {
      const rt::Fault f = planner::run_launch(op, nullptr, env);
      Args a;
      std::memcpy(&a, op.launch.params, sizeof a);
      a.b[17] += 1;
      return f;
    }
    rt::LaunchOp op;
  };
  struct WrongPass final : planner::Pass {
    const char* name() const override { return "wrong"; }
    int order() const override { return 10; }
    bool default_on() const override { return false; }
    bool run(planner::PendingGraph& g) override {
      const uint32_t id[1] = {0};
      return g.replace(id, std::make_unique<Wrong>(g.node(0).op->launch)) == GW_OK;
    }
  };
  planner::add_pass(std::make_unique<WrongPass>());
  TestFootprints f;
  Only only({"wrong"});
  Checked checked;
  Memory m(3, 64, 1);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);
  x.launch(copy, 0, 2, -1, 2);
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // in a process of its own: the engine does not work in a forked child
  EXPECT_DEATH(run(log), "wrong computed a wrong result");
}

TEST(Elide, DropsDeadLaunchesOnly) {
  TestFootprints f;
  Checked checked;
  Only only({"elide"});
  Memory m(4, 4096, 1);
  TestPlan copy(scale(), 4096, 1);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);                                        // dead: only read by a dead launch
  x.launch(copy, 1, 2, -1, 3);                                        // dead: overwritten
  x.launch(copy, 0, 2, -1, 4);
  x.launch(copy, 2, 3, -1, 5);
  x.free(1);
  const uint64_t before = counter("launches.elided");
  run(log);
  EXPECT_EQ(counter("launches.elided") - before, 2u);
  m.expect_equal("elide");
}

TEST(ElideRepeats, RunsRepeatedLaunchesOnce) {
  TestFootprints f;
  Checked checked;
  Only only({"elide-repeats"});
  Memory m(3, 4096, 1);
  TestPlan copy(scale(), 4096, 1), inc(increment(), 4096, 1);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);
  x.launch(copy, 0, 1, -1, 2);                                        // the same again
  x.launch(inc, -1, 1, -1, 1);
  x.launch(inc, -1, 1, -1, 1);                                        // not the same: reads what it writes
  x.launch(copy, 0, 1, -1, 2);                                        // needed: somebody changed the output
  x.launch(inc, -1, 0, -1, 1);
  x.launch(copy, 0, 1, -1, 2);                                        // needed: the input changed
  const uint64_t before = counter("threads.skipped");
  run(log);
  EXPECT_EQ(counter("threads.skipped") - before, 4096u);
  m.expect_equal("elide-repeats");
}

TEST(Fuse, KeepsDeadTemporariesInScratch) {
  TestFootprints f;
  Only only({"fuse"});
  const uint32_t n = 1 << 20;
  Memory m(6, n, 1);
  TestPlan copy(scale(), n, 1), sum(add(), n, 1);
  TestLog log;
  Machine x{m, log};
  std::fill_n(m.device[2], n, 1e9f);
  std::fill(m.model[2].begin(), m.model[2].end(), 1e9f);
  float* t1 = m.device[1];
  std::vector<float> t1_before(t1, t1 + n);
  x.launch(copy, 0, 1, -1, 2);
  x.launch(copy, 1, 2, -1, 3);
  x.launch(sum, 1, 2, 3, 0);
  x.free(1);
  x.launch(sum, 3, 0, 4, 0);
  const uint64_t before = counter("fuse.scratch_arrays"), fused = counter("launches.fused");
  run(log);
  EXPECT_EQ(counter("fuse.scratch_arrays") - before, 1u);
  EXPECT_EQ(counter("launches.fused") - fused, 4u);
  m.expect_equal("fuse");
}

TEST(Fuse, CutsOnlyAlongAxesWithoutDependences) {
  TestFootprints f;
  Checked checked;
  Only only({"fuse"});
  Memory m(4, 512 * 256, 1);
  TestPlan blur(blur_x(), 512, 256), copy(scale(), 512, 256), stencil(jacobi(), 512, 256);
  TestLog log;
  Machine x{m, log};
  x.launch(copy, 0, 1, -1, 2);
  x.launch(blur, 1, 2, -1, 0);                                        // rows are independent, cells of a row are not
  x.launch(blur, 2, 3, -1, 0);
  const uint64_t fused = counter("launches.fused");
  run(log);
  EXPECT_EQ(counter("launches.fused") - fused, 3u);
  m.expect_equal("rows");
  TestLog log2;
  Machine y{m, log2};
  y.launch(stencil, 0, 1, -1, 0);
  y.launch(stencil, 1, 2, -1, 0);                                     // neighbours along both axes: not for this pass
  const uint64_t fused2 = counter("launches.fused");
  run(log2);
  EXPECT_EQ(counter("launches.fused") - fused2, 0u);
  m.expect_equal("stencil");
}

// Loops of every shape the pass knows, and some it must leave alone.
TEST(Loops, ComputeTheSameAsTheirLaunches) {
  TestFootprints f;
  Checked checked;
  constexpr uint32_t kCells = 96 * 32;
  TestPlan small(scale(), 64, 1), small_add(axpy(), 64, 1), whole(axpy(), kCells, 1), whole_inc(increment(), kCells, 1), grid(jacobi(), 96, 32), row(blur_x(), 96, 32);
  for (const std::vector<std::string>& passes : {std::vector<std::string>{"loops"}, {"time-tile"}, {"loops", "time-tile", "fuse"}}) {
    Only only(passes);
    for (uint64_t iters : {1, 2, 7, 40}) {
      for (uint64_t reps : {1, 3}) {
        Memory m(4, kCells, uint32_t(iters * 10 + reps));
        TestLog log;
        Machine x{m, log};
        const int64_t w = 64;
        x.loop({{&small, 0, 1, -1, 2, w, w}}, iters, reps);                                       // independent iterations
        x.loop({{&small_add, 0, 1, -1, 0.5f, w, w}, {&small, 1, 2, -1, 0.5f, w, w}}, iters, reps);  // independent, and in order inside
        x.loop({{&small_add, 1, 1, -1, 0.5f, 0, 0}}, iters, reps);                                // the same cells every time
        x.loop({{&small, 2, 2, -1, 1.5f, w, 0}}, iters, 1);                                       // all write the same place
        x.loop({{&whole, 0, 1, -1, 0.25f}, {&whole_inc, -1, 1, -1, 1}}, iters, reps);             // tiles
        x.loop({{&small, 3, 3, -1, 0.5f, w, w}}, iters, reps);
        x.loop({{&row, 0, 1, -1, 0}, {&row, 1, 2, -1, 0}, {&row, 2, 0, -1, 0}}, iters, reps);       // rows
        x.loop({{&grid, 0, 1, -1, 0}, {&grid, 1, 0, -1, 0}}, iters, reps);                          // time tiles
        run(log);
        ASSERT_EQ(log.fault(), 0u);
        ASSERT_NO_FATAL_FAILURE(m.expect_equal("loops")) << iters << " x " << reps;
      }
    }
  }
}

TEST(Loops, ACopyChainThroughMemoryIsNotReordered) {
  TestFootprints f;
  Only only({"loops"});
  Memory m(1, 64 * 64, 1);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  Machine x{m, log};
  x.loop({{&copy, 0, 0, -1, 2, 64, 64}}, 1);
  // cells[i + 1] = 0.5 * cells[i]: each iteration needs the one before it
  Args first{m.device[0], m.device[0] + 64, nullptr, 0.5f, 64, 1}, second{m.device[0] + 64, m.device[0] + 128, nullptr, 0.5f, 64, 1};
  log.loop({{&copy, first}}, {second}, 60);
  for (int i = 0; i < 60; i++) copy.run_reference({&m.model[0][size_t(64 * i)], &m.model[0][size_t(64 * i + 64)], nullptr, 0.5f, 64, 1});
  run(log);
  m.expect_equal("chain");
}

TEST(TimeTile, TilesAnUnmodifiedJacobi) {
  TestFootprints f;
  Only only({"time-tile"});
  const uint32_t nx = 1024, ny = 512;
  Memory m(2, nx * ny, 3);
  TestPlan stencil(jacobi(), nx, ny);
  TestLog log;
  Machine x{m, log};
  const uint64_t before = counter("timetile.launches");
  for (int t = 0; t < 40; t++) x.launch(stencil, t & 1, 1 - (t & 1), -1, 0);
  x.loop({{&stencil, 0, 1, -1, 0}, {&stencil, 1, 0, -1, 0}}, 60);
  run(log);
  EXPECT_GE(counter("timetile.launches") - before, 100u);
  m.expect_equal("jacobi");
}

// Random programs under every set of passes.
class RandomPrograms : public ::testing::TestWithParam<size_t> {};
TEST_P(RandomPrograms, GiveTheSameMemory) {
  TestFootprints f;
  Checked checked;
  Only only(kPassSets[GetParam()]);
  std::mt19937 rng(uint32_t(100 + GetParam()));
  constexpr uint32_t kCells = 64 * 48;
  std::vector<std::unique_ptr<TestPlan>> flat, wide, grid;
  for (const KernelText* k : {&scale(), &axpy(), &add(), &increment(), &mystery()}) {
    flat.push_back(std::make_unique<TestPlan>(*k, 1024, 1));
    wide.push_back(std::make_unique<TestPlan>(*k, kCells, 1));
    grid.push_back(std::make_unique<TestPlan>(*k, 64, 48, 16));
  }
  grid.push_back(std::make_unique<TestPlan>(jacobi(), 64, 48, 16));
  grid.push_back(std::make_unique<TestPlan>(blur_x(), 64, 48, 16));
  for (int round = 0; round < 150; round++) {
    Memory m(5, kCells, uint32_t(round));
    TestLog log;
    Machine x{m, log};
    const int steps = 2 + int(rng() % 30);
    auto array = [&] {
      int i;
      do i = int(rng() % 5); while (m.freed[size_t(i)]);
      return i;
    };
    auto other = [&](int not_this) {
      for (int i = 0; i < 5; i++) if (i != not_this && !m.freed[size_t(i)]) return i;
      return -1;
    };
    int living = 5;
    for (int s = 0; s < steps; s++) {
      const uint32_t what = rng() % 40;
      if (what == 0 && living > 2) {
        x.free(array());
        living--;
      } else if (what == 1) {
        x.set(array(), rng() % 2 ? 0 : 0x3f800000u, 1 + rng() % kCells);
      } else if (what == 2) {
        x.copy(array(), array(), 1 + rng() % kCells);
      } else if (what == 3) {
        log.event(rng() % 2);
      } else {
        auto& family = rng() % 4 == 0 ? flat : rng() % 3 == 0 ? wide : grid;
        const bool rare = rng() % 12 == 0;
        size_t k = rng() % family.size();
        if (k == 4 && !rare) k = 0;
        const float factor = float(int(rng() % 5)) * 0.5f - 1.0f;
        const int a = array(), c = array();
        int b = array();
        size_t off_a = 0, off_b = 0;
        if (&family == &flat) {
          off_a = rng() % (kCells - 1024);
          off_b = rng() % 4 * 256;
        }
        // No data races: a thread must not read what another thread of the launch writes.
        const bool stencil = &family == &grid && k >= 5;
        if (stencil && a == b) b = a == c ? (living > 1 ? other(a) : -1) : c;
        if (stencil && (b < 0 || a == b)) continue;
        if (a == b) off_b = off_a;
        if (a == c) off_a = 0;
        if (b == c) off_b = 0;
        if (a == b && b == c) off_a = off_b = 0;
        x.launch(*family[k], a, b, c, factor, off_a, off_b);
      }
    }
    run(log);
    ASSERT_EQ(log.fault(), 0u);
    ASSERT_NO_FATAL_FAILURE(m.expect_equal("random program")) << "round " << round;
  }
}
INSTANTIATE_TEST_SUITE_P(PassSets, RandomPrograms, ::testing::Range(size_t(0), kPassSets.size()));
