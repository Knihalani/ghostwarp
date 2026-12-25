// The graph: byte sets, dependences, liveness, and the rules for rewriting it.
#include <random>
#include <set>

#include "test_programs.h"

using namespace gw;
using namespace gwpt;
using planner::PendingGraph;
using planner::RangeSet;
using Id = PendingGraph::Id;

namespace {

struct Nothing : planner::Action {
  explicit Nothing(double ns = 1, uint32_t contract = 0) : ns_(ns), contract_(contract) {}
  planner::ActionInfo info() const override {
    planner::ActionInfo i;
    i.pass = "test";
    i.est_ns = ns_;
    i.used_contract = contract_;
    return i;
  }
  rt::Fault run(planner::ExecEnv&) override { return rt::kNoFault; }
  double ns_;
  uint32_t contract_;
};
std::unique_ptr<planner::Action> bid(double ns, uint32_t contract = 0) { return std::make_unique<Nothing>(ns, contract); }

// A graph over everything in the log.
struct Graph {
  explicit Graph(TestLog& log) {
    auto i = std::make_unique<PendingGraph::Impl>();
    impl = i.get();
    for (uint64_t s = log.head(); s < log.tail(); s++) EXPECT_TRUE(impl->add(log.at(s), s));
    impl->link();
    g = std::make_unique<PendingGraph>(std::move(i));
  }
  PendingGraph* operator->() { return g.get(); }
  PendingGraph::Impl* impl;
  std::unique_ptr<PendingGraph> g;
};

struct Buffers {
  explicit Buffers(size_t n, size_t cells) {
    for (size_t i = 0; i < n; i++) v.push_back(static_cast<float*>(rt::arena_alloc(cells * 4)));
  }
  ~Buffers() { for (float* p : v) if (rt::arena_range(uintptr_t(p)).size()) rt::arena_free(p); }
  float* operator[](size_t i) const { return v[i]; }
  std::vector<float*> v;
};
Range all_of(float* p) { return rt::arena_range(uintptr_t(p)); }

}  // namespace

TEST(RangeSet, AgreesWithASetOfBytes) {
  std::mt19937 rng(7);
  for (int round = 0; round < 300; round++) {
    RangeSet s;
    std::set<uintptr_t> model;
    for (int step = 0; step < 30; step++) {
      const uintptr_t lo = rng() % 60, hi = lo + rng() % 12;
      const Range r{lo, hi};
      bool all = true, any = false;
      for (uintptr_t x = lo; x < hi; x++) (model.count(x) ? any : all) = model.count(x) != 0;
      ASSERT_EQ(s.contains(r), all);
      ASSERT_EQ(s.overlaps(r), any);
      const bool insert = rng() % 3 != 0;
      insert ? s.add(r) : s.remove(r);
      for (uintptr_t x = lo; x < hi; x++) insert ? (void)model.insert(x) : (void)model.erase(x);
      size_t bytes = 0;
      for (size_t i = 0; i < s.ranges().size(); i++) {
        bytes += s.ranges()[i].size();
        ASSERT_LT(s.ranges()[i].lo, s.ranges()[i].hi);
        if (i) ASSERT_LT(s.ranges()[i - 1].hi, s.ranges()[i].lo);
      }
      ASSERT_EQ(bytes, model.size());
      for (uintptr_t x : model) ASSERT_TRUE(s.contains({x, x + 1}));
    }
  }
}

TEST(Overwritten, OnlyDenseWritesCount) {
  TestFootprints f;
  Buffers b(2, 64 * 16);
  TestPlan full(scale(), 64, 16), inner(jacobi(), 64, 16);
  TestLog log;
  log.launch(full, {b[0], b[1], nullptr, 1, 64, 16});
  log.launch(inner, {b[0], b[1], nullptr, 1, 64, 16});
  Graph g(log);
  RangeSet s;
  planner::add_overwritten(log.at(0), *g->node(0).fp, &s);
  EXPECT_TRUE(s.contains(all_of(b[1])));
  s.clear();
  planner::add_overwritten(log.at(1), *g->node(1).fp, &s);
  EXPECT_FALSE(s.contains(all_of(b[1])));
  EXPECT_EQ(s.ranges().size(), 14u);                                  // one run per interior row
  EXPECT_TRUE(s.contains({uintptr_t(b[1] + 64 + 1), uintptr_t(b[1] + 64 + 63)}));
  EXPECT_FALSE(s.overlaps({uintptr_t(b[1]), uintptr_t(b[1] + 64 + 1)}));
}

TEST(Graph, DependencesComeFromAddresses) {
  TestFootprints f;
  Buffers b(5, 64);
  TestPlan copy(scale(), 64, 1), sum(add(), 64, 1);
  TestLog log;
  log.launch(copy, {b[0], b[1], nullptr, 2, 64, 1});                  // 0: 0 -> 1
  log.launch(copy, {b[0], b[2], nullptr, 3, 64, 1});                  // 1: 0 -> 2
  log.launch(sum, {b[1], b[2], b[3], 0, 64, 1});                      // 2: 1, 2 -> 3
  log.launch(copy, {b[3], b[0], nullptr, 1, 64, 1});                  // 3: 3 -> 0 (also overwrites what 0 and 1 read)
  log.launch(copy, {b[4], b[4], nullptr, 1, 64, 1});                  // 4: on its own
  Graph g(log);
  EXPECT_TRUE(g->preds(0).empty());
  EXPECT_TRUE(g->preds(1).empty());
  ASSERT_EQ(g->preds(2).size(), 2u);
  ASSERT_EQ(g->preds(3).size(), 1u);                                  // reduced: 0 and 1 are reached through 2
  EXPECT_EQ(g->preds(3)[0], 2u);
  EXPECT_TRUE(g->preds(4).empty());
  EXPECT_TRUE(g->reaches(0, 3));
  EXPECT_FALSE(g->reaches(0, 1));
  EXPECT_FALSE(g->reaches(3, 0));
}

TEST(Graph, UnknownFootprintsAndTimingEventsSeparate) {
  TestFootprints f;
  Buffers b(4, 64);
  TestPlan copy(scale(), 64, 1), unknown(mystery(), 64, 1);
  TestLog log;
  log.launch(copy, {b[0], b[1], nullptr, 2, 64, 1});
  log.launch(unknown, {b[2], b[3], nullptr, 2, 64, 1});
  log.event(false);
  log.event(true);
  log.launch(copy, {b[0], b[2], nullptr, 2, 64, 1});
  Graph g(log);
  EXPECT_TRUE(g->reaches(0, 1));
  EXPECT_FALSE(g->node(2).fence);
  EXPECT_TRUE(g->node(3).fence);
  EXPECT_TRUE(g->reaches(1, 3));
  EXPECT_TRUE(g->reaches(3, 4));
  const Id fence[1] = {3};
  EXPECT_EQ(g->replace(fence, bid(1)), GW_ERROR_INVALID_VALUE);
}

TEST(Graph, RandomDependencesAreTransitiveClosures) {
  TestFootprints f;
  std::mt19937 rng(11);
  TestPlan copy(scale(), 32, 1), sum(add(), 32, 1);
  for (int round = 0; round < 40; round++) {
    Buffers b(3, 256);
    TestLog log;
    const uint32_t n = 3 + rng() % 90;
    auto at = [&] { return b[rng() % 3] + 16 * (rng() % 15); };
    for (uint32_t i = 0; i < n; i++) rng() % 2 ? log.launch(copy, {at(), at(), nullptr, 1, 32, 1}) : log.launch(sum, {at(), at(), at(), 1, 32, 1});
    Graph g(log);
    std::vector<std::vector<bool>> want(n, std::vector<bool>(n));
    auto touch = [](const std::vector<Range>& x, const std::vector<Range>& y) { for (auto& p : x) for (auto& q : y) if (p.overlaps(q)) return true; return false; };
    for (uint32_t j = 0; j < n; j++) {
      for (uint32_t i = 0; i < j; i++) {
        const auto &p = *g->node(i).fp, &q = *g->node(j).fp;
        if (touch(p.writes, q.reads) || touch(p.writes, q.writes) || touch(p.reads, q.writes)) want[i][j] = true;
      }
    }
    for (uint32_t k = 0; k < n; k++) for (uint32_t i = 0; i < k; i++) for (uint32_t j = k + 1; j < n; j++) if (want[i][k] && want[k][j]) want[i][j] = true;
    for (uint32_t j = 0; j < n; j++) {
      for (uint32_t i = 0; i < j; i++) ASSERT_EQ(g->reaches(i, j), want[i][j]) << i << " -> " << j;
      for (Id p : g->preds(j)) for (Id q : g->preds(j)) EXPECT_FALSE(g->reaches(p, q)) << "not reduced";
    }
  }
}

TEST(Graph, LivenessNeedsAProof) {
  TestFootprints f;
  Buffers b(4, 64 * 16);
  TestPlan copy(scale(), 64, 16), inner(jacobi(), 64, 16), unknown(mystery(), 64, 16);
  const Args a01{b[0], b[1], nullptr, 2, 64, 16}, a12{b[1], b[2], nullptr, 2, 64, 16}, a21{b[2], b[1], nullptr, 2, 64, 16};
  {
    TestLog log;
    log.launch(copy, a01);
    log.launch(copy, a12);
    Graph g(log);
    EXPECT_TRUE(g->live_after(all_of(b[1]), 0));                      // read by the next launch
    EXPECT_TRUE(g->live_after(all_of(b[1]), 1));                      // still allocated at the end
  }
  {
    TestLog log;
    log.launch(copy, a01);
    log.launch(copy, a21);
    Graph g(log);
    EXPECT_FALSE(g->live_after(all_of(b[1]), 0));                     // overwritten before anybody looks
    EXPECT_TRUE(g->live_after(all_of(b[1]), 1));
  }
  {
    TestLog log;
    log.launch(copy, a01);
    log.launch(inner, a21);
    Graph g(log);
    EXPECT_TRUE(g->live_after(all_of(b[1]), 0));                      // the rim survives
    EXPECT_FALSE(g->live_after({uintptr_t(b[1] + 65), uintptr_t(b[1] + 127)}, 0));
  }
  {
    TestLog log;
    log.launch(copy, a01);
    log.launch(copy, a12);
    log.free(b[1]);
    log.launch(unknown, {b[0], b[3], nullptr, 2, 64, 16});
    Graph g(log);
    EXPECT_TRUE(g->live_after(all_of(b[1]), 0));
    EXPECT_FALSE(g->live_after(all_of(b[1]), 1));                     // freed
    EXPECT_TRUE(g->live_after(all_of(b[0]), 1));                      // the unknown launch may read it
  }
  void* host = rt::arena_alloc(4096, GW_MEM_HOST);
  {
    TestLog log;
    log.set(host, 1, 1024);
    log.set(host, 2, 1024);
    Graph g(log);
    EXPECT_TRUE(g->live_after({uintptr_t(host), uintptr_t(host) + 4096}, 0));  // the host may be polling it
  }
  rt::arena_free(host);
}

TEST(Graph, ReplaceRefusesCyclesPartialOverlapsAndForeignRelaxations) {
  TestFootprints f;
  Buffers b(6, 64);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  auto step = [&](int from, int to, uint32_t contract) { log.launch(copy, {b[size_t(from)], b[size_t(to)], nullptr, 2, 64, 1}, contract); };
  step(0, 1, GW_CONTRACT_REASSOC);
  step(1, 2, GW_CONTRACT_REASSOC | GW_CONTRACT_FTZ);
  step(2, 3, 0);
  step(4, 5, 0);
  Graph g(log);
  auto replace = [&](std::vector<Id> ids, double ns, uint32_t contract = 0) { return g->replace(ids, bid(ns, contract)); };
  EXPECT_EQ(replace({0, 2}, 1), GW_ERROR_INVALID_VALUE);              // 1 lies between them
  EXPECT_EQ(replace({1, 0}, 1), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(replace({0, 1}, 1, GW_CONTRACT_FTZ), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(g->contract(std::vector<Id>{0, 1}), uint32_t(GW_CONTRACT_REASSOC));
  EXPECT_EQ(replace({0, 3}, 100), GW_OK);
  EXPECT_EQ(replace({0, 1}, 1), GW_ERROR_INVALID_VALUE);              // would tear the group {0, 3} apart
  EXPECT_EQ(replace({1, 2}, 10), GW_OK);
  ASSERT_NE(g->covered_by(1), nullptr);
  EXPECT_EQ(g->covered_by(1)->est_ns, 10);
  EXPECT_EQ(g->group(2).size(), 2u);
  EXPECT_EQ(replace({0, 1, 2, 3}, 110), GW_ERROR_NOT_PERMITTED);      // no faster than 100 + 10
  EXPECT_EQ(g->group(0).size(), 2u);
  EXPECT_EQ(replace({0, 1, 2, 3}, 109, GW_CONTRACT_FTZ), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(replace({0, 1, 2, 3}, 109), GW_OK);
  EXPECT_EQ(g->group(0).size(), 4u);
}

TEST(Graph, GroupsMustNotDependOnEachOtherInACircle) {
  TestFootprints f;
  Buffers b(4, 64);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  log.launch(copy, {b[0], b[1], nullptr, 2, 64, 1});                  // 0
  log.launch(copy, {b[2], b[3], nullptr, 2, 64, 1});                  // 1
  log.launch(copy, {b[1], b[0], nullptr, 2, 64, 1});                  // 2 after 0
  log.launch(copy, {b[3], b[2], nullptr, 2, 64, 1});                  // 3 after 1
  Graph g(log);
  EXPECT_EQ(g->replace(std::vector<Id>{0, 3}, bid(1)), GW_OK);
  EXPECT_EQ(g->replace(std::vector<Id>{1, 2}, bid(1)), GW_ERROR_INVALID_VALUE);  // {0,3} -> 2 and 1 -> {0,3}
}

TEST(Graph, KillNeedsDeadBytes) {
  TestFootprints f;
  Buffers b(4, 64);
  TestPlan copy(scale(), 64, 1);
  TestLog log;
  log.launch(copy, {b[0], b[1], nullptr, 2, 64, 1});                  // 0: only read by 1
  log.launch(copy, {b[1], b[2], nullptr, 2, 64, 1});                  // 1: overwritten by 2
  log.launch(copy, {b[0], b[2], nullptr, 3, 64, 1});                  // 2
  log.free(b[1]);                                                     // 3
  Graph g(log);
  EXPECT_EQ(g->kill(std::vector<Id>{0}, "test"), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(g->kill(std::vector<Id>{2}, "test"), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(g->kill(std::vector<Id>{0, 1}, "test"), GW_OK);           // together they are dead
  EXPECT_EQ(g->node(0).state, PendingGraph::State::Dead);
  EXPECT_TRUE(g->preds(2).empty());
}

TEST(Graph, SignaturesForgetAddressesButNotAliasing) {
  TestFootprints f;
  TestPlan copy(scale(), 32, 1);
  auto signature = [&](const Buffers& b, int from, int off, int to, float s) {
    TestLog log;
    log.launch(copy, {b[size_t(from)] + off, b[size_t(to)], nullptr, s, 32, 1});
    log.launch(copy, {b[size_t(to)], b[size_t(from)], nullptr, s, 32, 1});
    Graph g(log);
    return g->signature(std::vector<Id>{0, 1});
  };
  Buffers x(3, 64), y(3, 64);
  const uint64_t h = signature(x, 0, 0, 1, 2);
  EXPECT_EQ(h, signature(y, 1, 0, 2, 2));
  EXPECT_NE(h, signature(y, 1, 4, 2, 2));
  EXPECT_NE(h, signature(y, 1, 0, 1, 2));
  EXPECT_NE(h, signature(y, 1, 0, 2, 3));
}

TEST(Graph, ExpandMakesTheSameLaunches) {
  TestFootprints f;
  Buffers b(2, 1024);
  TestPlan copy(scale(), 32, 1);
  for (uint64_t limit : {2, 6, 14, 100}) {
    TestLog log;
    log.launch(copy, {b[1] + 800, b[1] + 900, nullptr, 1, 32, 1});
    // for r < 2: for i < 7: { b0[32 i] -> b1[32 i]; b1[32 i] -> b0[256 + 32 i] }
    log.loop({{&copy, {b[0], b[1], nullptr, 2, 32, 1}}, {&copy, {b[1], b[0] + 256, nullptr, 2, 32, 1}}},
             {{b[0] + 32, b[1] + 32, nullptr, 2, 32, 1}, {b[1] + 32, b[0] + 288, nullptr, 2, 32, 1}}, 7, 2);
    log.launch(copy, {b[1] + 800, b[1] + 900, nullptr, 1, 32, 1});
    Graph g(log);
    EXPECT_TRUE(g->node(1).fp->known);
    ASSERT_EQ(g->node(1).fp->writes.size(), 2u);
    EXPECT_EQ(g->node(1).fp->writes[0].size() + g->node(1).fp->writes[1].size(), 2 * 7 * 32 * 4u);
    ASSERT_EQ(g->expand(1, limit), GW_OK);
    std::vector<std::pair<uint64_t, uint64_t>> got, want;
    auto collect = [&](const rt::LaunchOp& op) {
      Args a;
      std::memcpy(&a, op.launch.params, sizeof a);
      got.push_back({uint64_t(a.a), uint64_t(a.b)});
    };
    uint64_t singles = 0;
    for (Id i = 1; i + 1 < g->size(); i++) {
      const rt::Op& op = *g->node(i).op;
      if (op.kind == rt::OpKind::Launch) {
        singles++;
        collect(op.launch);
        continue;
      }
      planner::LoopLaunch l;
      for (uint64_t r = 0; r < op.loop->reps; r++) for (uint64_t it = 0; it < op.loop->iters; it++) for (uint32_t k = 0; k < op.loop->period; k++) {
        l.set(*op.loop, it, k);
        collect(l.op);
      }
    }
    for (int r = 0; r < 2; r++) for (int i = 0; i < 7; i++) {
      want.push_back({uint64_t(b[0] + 32 * i), uint64_t(b[1] + 32 * i)});
      want.push_back({uint64_t(b[1] + 32 * i), uint64_t(b[0] + 256 + 32 * i)});
    }
    EXPECT_EQ(got, want) << "limit " << limit;
    EXPECT_LE(singles, limit);
    g.impl->undo_unused_expansions();
    EXPECT_EQ(g->size(), 3u);
    EXPECT_EQ(g->node(1).op, &log.at(1));
  }
}

TEST(Graph, UndoKeepsWhatIsUsed) {
  TestFootprints f;
  Buffers b(2, 1024);
  TestPlan copy(scale(), 32, 1);
  TestLog log;
  log.loop({{&copy, {b[0], b[1], nullptr, 2, 32, 1}}}, {{b[0] + 32, b[1] + 32, nullptr, 2, 32, 1}}, 20);
  Graph g(log);
  ASSERT_EQ(g->expand(0, 4), GW_OK);
  ASSERT_EQ(g->size(), 5u);
  ASSERT_EQ(g->expand(4, 4), GW_OK);                                  // the rest of the rest
  ASSERT_EQ(g->size(), 9u);
  EXPECT_EQ(g->replace(std::vector<Id>{1, 2}, bid(1)), GW_OK);
  g.impl->undo_unused_expansions();
  EXPECT_EQ(g->size(), 5u);                                           // the second expansion is gone, the first is in use
  EXPECT_EQ(g->node(4).op->kind, rt::OpKind::LaunchLoop);
  EXPECT_EQ(g->node(4).op->loop->iters, 16u);
  EXPECT_EQ(g->group(1).size(), 2u);
}
