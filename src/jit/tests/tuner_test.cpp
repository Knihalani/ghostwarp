// tuner_test.cpp - races, special variants, learned costs. Run times are made up by the tests, so nothing depends on the machine.
#include <cmath>

#include "engine_fixture.h"

using namespace gw;
using jit::BackendId;
using jit::Tuner;

namespace {

class Tuning : public gwt::EngineTest {
 protected:
  void SetUp() override {
    EngineTest::SetUp();
    config_for_tests().tune = true;
    config_for_tests().background = false;  // compiled when asked for: every launch is reproducible
  }
  // The scale kernel over 1024 numbers with factor n. `ns`: time per thread that is reported for a variant.
  template <class Cost> const jit::Variant* launch(jit::Kernel& k, int32_t n, Cost ns, uint32_t grid = 64, const analysis::ConcreteFootprint* fp = nullptr) {
    data_.assign(size_t(grid) * 16, 3);
    gwt::Call call(grid, 16);
    call.with(data_.data(), n);
    jit::LaunchPlan* p = *k.plan({grid, 1, 1}, {16, 1, 1}, 0, 0);
    call.launch.plan = p;
    auto c = Tuner::get().choose(*p, call.launch, fp);
    if (!c.ok()) { ADD_FAILURE() << c.error().detail; return nullptr; }
    for (uint32_t i = 0; i < c->n; i++) EXPECT_TRUE(jit::admissible(*c->v[i], *p, call.launch, fp));
    const jit::Variant* used = nullptr;
    for (uint32_t b = 0; b < grid; b += 16) {
      used = Tuner::get().pick(*c, *p, b / 16);
      used->blocks(&call.launch, &rt::worker_ctx(0), b, b + 16);
      Tuner::get().report(*p, used, 256, uint64_t(256 * ns(*used)));
    }
    for (int32_t v : data_) EXPECT_EQ(v, 3 * n);
    return used;
  }
  static jit::PlanClass& class_of(jit::Kernel& k, uint32_t grid = 64) { return *(*k.plan({grid, 1, 1}, {16, 1, 1}, 0, 0))->cls; }
  std::shared_ptr<jit::Program> program() { return gwt::IrProgram().kernel(gwt::kScaleIR, gwt::scale_info()).load(); }

 private:
  std::vector<int32_t> data_;
};

double always_1000(const jit::Variant&) { return 1000; }

}  // namespace

TEST_F(Tuning, TheFasterVariantWinsWhateverItsProposalSaid) {
  wfv->use_guards = false;
  jit::Proposal a, b, c;
  a.spec.tile.rows = 1, a.cost = 1.0;
  b.spec.tile.rows = 2, b.cost = 1.1;
  c.spec.tile.rows = 3, c.cost = 1.2;
  wfv->proposals = {a, b, c};
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  auto cost = [](const jit::Variant& v) { return v.spec.tile.rows == 2 ? 500.0 : 1000.0; };
  for (int i = 0; i < 80; i++) launch(k, i, cost);
  EXPECT_EQ(class_of(k).tuning, 2);
  EXPECT_EQ(class_of(k).best.load()->spec.tile.rows, 2);
  EXPECT_EQ(launch(k, 1000, cost)->spec.tile.rows, 2);
}

// One of the two chunks of each slot has eighty times as much work, like some rows of a Mandelbrot picture, and it is the same one in every launch. The faster variant
// once lost such races whenever it happened to get the heavy chunks.
TEST_F(Tuning, ChunksWithUnequalWorkDoNotDecideTheRace) {
  wfv->use_guards = false;
  jit::Proposal slow, fast;
  slow.spec.tile.rows = 1, slow.cost = 1.0;
  fast.spec.tile.rows = 2, fast.cost = 1.1;
  for (const uint32_t heavy : {0u, 1u}) {
    wfv->proposals = {slow, fast};
    auto prog = program();
    jit::Kernel& k = **prog->kernel("scale");
    std::vector<int32_t> data(128 * 16, 3);
    for (int32_t n = 0; n < 600; n++) {
      gwt::Call call(128, 16);
      call.with(data.data(), n);
      jit::LaunchPlan* p = *k.plan({128, 1, 1}, {16, 1, 1}, 0, 0);
      call.launch.plan = p;
      auto c = Tuner::get().choose(*p, call.launch, nullptr);
      ASSERT_TRUE(c.ok()) << c.error().detail;
      for (uint32_t chunk = 0; chunk < 8; chunk++) {
        const jit::Variant* v = Tuner::get().pick(*c, *p, chunk / 2);
        const double ns = ((chunk + chunk / 2) % 2 == heavy ? 4000.0 : 50.0) * (v->spec.tile.rows == 2 ? 1 : 3);
        Tuner::get().report(*p, v, 256, uint64_t(256 * ns));
      }
    }
    EXPECT_EQ(class_of(k, 128).tuning, 2);
    EXPECT_EQ(class_of(k, 128).best.load()->spec.tile.rows, 2) << "heavy chunks: " << heavy;
  }
}

// Chunks that take too little time are not reported. The interpreter's always take long enough, and it once won against vector code of which nothing was known but
// that it was too fast to be timed.
TEST_F(Tuning, NobodyLosesForBeingTooFastToMeasure) {
  wfv->use_guards = false;
  jit::Proposal slow, fast;
  slow.spec.tile.rows = 1, slow.cost = 40;
  fast.spec.tile.rows = 2, fast.cost = 1;
  wfv->proposals = {slow, fast};
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  std::vector<int32_t> data(64 * 16, 3);
  for (int32_t n = 0; n < 400; n++) {
    gwt::Call call(64, 16);
    call.with(data.data(), n);
    jit::LaunchPlan* p = *k.plan({64, 1, 1}, {16, 1, 1}, 0, 0);
    call.launch.plan = p;
    auto c = Tuner::get().choose(*p, call.launch, nullptr);
    ASSERT_TRUE(c.ok()) << c.error().detail;
    if (!n) jit::variant_arrived(static_cast<jit::ClassState&>(*p->cls), *k.variant(slow.spec), slow.cost);
    if (!n) jit::variant_arrived(static_cast<jit::ClassState&>(*p->cls), *k.variant(fast.spec), fast.cost);
    for (uint32_t chunk = 0; chunk < 4; chunk++) {
      const jit::Variant* v = Tuner::get().pick(*c, *p, chunk);
      if (v->spec.tile.rows == 1) Tuner::get().report(*p, v, 256, 40000);
    }
  }
  EXPECT_EQ(class_of(k).best.load()->spec.tile.rows, 2);
}

// What is best for a small grid need not be best for a large one.
TEST_F(Tuning, BorrowedCodeHasToCompete) {
  wfv->use_guards = false;
  jit::Proposal a, b;
  a.spec.tile.rows = 1, a.cost = 1.0;
  b.spec.tile.rows = 2, b.cost = 1.1;
  wfv->proposals = {a, b};
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  auto small = [](const jit::Variant& v) { return v.spec.tile.rows == 1 ? 100.0 : 300.0; };
  auto large = [](const jit::Variant& v) { return v.spec.tile.rows == 2 ? 100.0 : 300.0; };
  for (int i = 0; i < 300; i++) launch(k, i, small, 64);
  EXPECT_EQ(class_of(k, 64).best.load()->spec.tile.rows, 1);
  for (int i = 0; i < 300; i++) launch(k, i, large, 1024);
  EXPECT_EQ(class_of(k, 1024).best.load()->spec.tile.rows, 2);
  EXPECT_EQ(class_of(k, 64).best.load()->spec.tile.rows, 1);
}

TEST_F(Tuning, GuardedCodeStaysInUseAfterSettling) {
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  auto cost = [](const jit::Variant& v) { return v.traits.guards.empty() ? 1000.0 : 300.0; };
  for (int i = 0; i < 200; i++) launch(k, 7, cost);
  EXPECT_EQ(class_of(k).tuning, 2);
  const jit::Variant* special = launch(k, 7, cost);
  ASSERT_EQ(special->traits.guards.size(), 1u);
  EXPECT_EQ(special->traits.guards[0].kind, jit::Guard::SlotEquals);
  EXPECT_EQ(special->traits.guards[0].value, 7u);
  EXPECT_TRUE(launch(k, 8, cost)->traits.guards.empty());  // another factor: the general one
  EXPECT_EQ(launch(k, 7, cost), special);
  // The new value stays: it gets a variant as well.
  for (int i = 0; i < 100; i++) launch(k, 9, cost);
  EXPECT_EQ(launch(k, 9, cost)->traits.guards[0].value, 9u);
  EXPECT_EQ(launch(k, 7, cost), special);
}

TEST_F(Tuning, SpecialCodeThatIsNotFasterGoes) {
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  for (int i = 0; i < 200; i++) launch(k, 7, always_1000);
  EXPECT_TRUE(launch(k, 7, always_1000)->traits.guards.empty());
  EXPECT_EQ(class_of(k).special.load(), nullptr);
  EXPECT_EQ(class_of(k).tuning, 2);
}

TEST_F(Tuning, ChangingParametersNeverGetSpecialCode) {
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  for (int i = 0; i < 200; i++) launch(k, i, always_1000, 64 + uint32_t(i % 2) * 16);
  EXPECT_EQ(class_of(k).special.load(), nullptr);
  EXPECT_LE(compiles(), 3u);  // one variant, and one or two that could have relied on alignment
}

TEST_F(Tuning, FactsAboutPointersNeedTheFootprint) {
  // Two pointer slots; the fake back end reports every NoAlias guard it gets.
  auto prog = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).load();
  jit::Kernel& k = **prog->kernel("saxpy");
  if (k.summary().footprint.accesses.empty()) GTEST_SKIP() << "analysis::summarise is a stub";
  jit::Variant v;
  v.traits.guards = {{jit::Guard::NoAlias, 1, 2}};
  jit::LaunchPlan& p = **k.plan({4, 1, 1}, {16, 1, 1}, 0, 0);
  gwt::Saxpy s(4, 16);
  analysis::ConcreteFootprint fp;
  fp.known = true;
  fp.accesses.resize(2);
  fp.accesses[0].slot = 1, fp.accesses[0].mode = analysis::Mode::Write, fp.accesses[0].hull = {1000, 1100};
  fp.accesses[1].slot = 2, fp.accesses[1].mode = analysis::Mode::Read, fp.accesses[1].hull = {1100, 1200};
  EXPECT_TRUE(jit::admissible(v, p, s.launch, &fp));
  fp.accesses[1].hull = {1099, 1200};
  EXPECT_FALSE(jit::admissible(v, p, s.launch, &fp));
  fp.accesses[0].mode = analysis::Mode::Read;
  EXPECT_TRUE(jit::admissible(v, p, s.launch, &fp));
  fp.known = false;
  EXPECT_FALSE(jit::admissible(v, p, s.launch, &fp));
  EXPECT_FALSE(jit::admissible(v, p, s.launch, nullptr));
}

TEST_F(Tuning, DecisionsSurviveTheProcess) {
  gwt::TemporaryDirectory dir;
  jit::engine().disk = jit::DiskCache(dir.path);
  jit::Proposal a, b;
  a.spec.tile.rows = 1, a.cost = 1.0;
  b.spec.tile.rows = 2, b.cost = 1.1;
  wfv->proposals = {a, b};
  auto cost = [](const jit::Variant& v) { return (v.spec.tile.rows == 2 ? 500.0 : 1000.0) * (v.traits.guards.empty() ? 1 : 0.5); };
  {
    auto prog = program();
    jit::Kernel& k = **prog->kernel("scale");
    for (int i = 0; i < 200; i++) launch(k, 7, cost);
    ASSERT_EQ(class_of(k).best.load()->spec.tile.rows, 2);
  }
  const uint64_t before = compiles();
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  const jit::Variant* first = launch(k, 7, cost);
  EXPECT_EQ(first->spec.tile.rows, 2);
  EXPECT_EQ(first->traits.guards.size(), 1u);
  EXPECT_EQ(compiles(), before);
}

// The special variant of an earlier process serves every launch from the start, so nothing is left to observe. The class once stayed in the state "racing" for
// ever as soon as a second general variant had arrived, which keeps launches out of batches and the planner from streaming.
TEST_F(Tuning, ProcessesWithRecordsSettleToo) {
  gwt::TemporaryDirectory dir;
  jit::engine().disk = jit::DiskCache(dir.path);
  jit::Proposal a, b;
  a.spec.tile.rows = 1, a.cost = 1.0;
  b.spec.tile.rows = 2, b.cost = 1.1;
  wfv->proposals = {a, b};
  auto cost = [](const jit::Variant& v) { return (v.spec.tile.rows == 2 ? 500.0 : 1000.0) * (v.traits.guards.empty() ? 1 : 0.5); };
  for (const bool late : {false, true, true}) {
    auto prog = program();
    jit::Kernel& k = **prog->kernel("scale");
    if (late) {
      ASSERT_EQ(launch(k, 7, cost)->traits.guards.size(), 1u);
      jit::ClassState& c = static_cast<jit::ClassState&>(class_of(k));
      jit::CompileSpec third = b.spec;
      third.tile.rows = 3;
      jit::Kernel::Impl::of(k).build_later(third, jit::Urgency::Background, [&c](const jit::Variant* v) { jit::variant_arrived(c, v, 1.0); });
      EXPECT_EQ(class_of(k).tuning, 1);
    }
    for (int i = 0; i < 100; i++) launch(k, 7, cost);
    EXPECT_EQ(class_of(k).tuning, 2) << (late ? "with a record" : "without");
    EXPECT_EQ(class_of(k).best.load()->spec.tile.rows, 2);
  }
}

// A record is a start, not a verdict: the launches of this process may be of another kind.
TEST_F(Tuning, RecordsDoNotEndTheSearch) {
  gwt::TemporaryDirectory dir;
  jit::engine().disk = jit::DiskCache(dir.path);
  jit::Proposal a, b;
  a.spec.tile.rows = 1, a.cost = 1.0;
  b.spec.tile.rows = 2, b.cost = 1.1;
  wfv->proposals = {a, b};
  auto guards = [](const jit::Variant& v) { return v.traits.guards.empty() ? 1 : 0.8; };
  auto small = [&](const jit::Variant& v) { return (v.spec.tile.rows == 2 ? 150.0 : 100.0) * guards(v); };
  auto large = [&](const jit::Variant& v) { return (v.spec.tile.rows == 2 ? 1000.0 : 3000.0) * guards(v); };
  {
    auto prog = program();
    jit::Kernel& k = **prog->kernel("scale");
    for (int i = 0; i < 300; i++) launch(k, 7, small);
    ASSERT_EQ(class_of(k).best.load()->spec.tile.rows, 1);
  }
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  for (int i = 0; i < 10; i++) EXPECT_EQ(launch(k, 7, small)->spec.tile.rows, 1);
  for (int i = 0; i < 1000; i++) launch(k, 7, large);
  EXPECT_EQ(launch(k, 7, large)->spec.tile.rows, 2);
  EXPECT_EQ(class_of(k).tuning, 2);
}

TEST_F(Tuning, CostsAreLearnedPerGridWhenTheSummaryDoesNotKnow) {
  auto prog = program();
  jit::Kernel& k = **prog->kernel("scale");
  jit::LaunchPlan& p = **k.plan({64, 1, 1}, {16, 1, 1}, 0, 0);
  gwt::Call call(64, 16);
  int32_t x[1024];
  call.with(&x[0], 1);
  const jit::Estimate before = jit::estimate(p, call.launch);
  const bool known = !analysis::has_unknown(k.summary().cost);
  EXPECT_EQ(before.trusted, known);
  EXPECT_GT(before.ns, 0);
  for (int i = 0; i < 40; i++) launch(k, 1, always_1000);
  const jit::Estimate after = jit::estimate(p, call.launch);
  EXPECT_TRUE(after.trusted);
  EXPECT_NEAR(after.ns, 1024 * 1000.0, 1024 * 100.0);
  gwt::Call larger(100, 16);
  larger.with(&x[0], 1);
  EXPECT_EQ(jit::estimate(**k.plan({100, 1, 1}, {16, 1, 1}, 0, 0), larger.launch).trusted, known);
}
