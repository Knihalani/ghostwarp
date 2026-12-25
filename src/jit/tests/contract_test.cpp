#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "jit/canonical.h"
#include "jit/engine.h"
#include "runtime/pool.h"
#include "support/fake_plan.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;

TEST(JitContract, SpecKeySeesEveryField) {
  jit::CompileSpec a, b;
  EXPECT_EQ(a.key(), b.key());
  b.tile.rows = 2; EXPECT_NE(a.key(), b.key()); b = a;
  b.nt = true; EXPECT_NE(a.key(), b.key()); b = a;
  b.block = {32, 1, 1}; EXPECT_NE(a.key(), b.key()); b = a;
  b.contract = GW_CONTRACT_FTZ; EXPECT_NE(a.key(), b.key()); b = a;
  b.fp16 = true; EXPECT_NE(a.key(), b.key()); b = a;
  b.inline_budget = 500; EXPECT_NE(a.key(), b.key()); b = a;
  b.guards = {{jit::Guard::NoAlias, 0, 1}}; EXPECT_NE(a.key(), b.key());
  a.guards = {{jit::Guard::NoAlias, 0, 2}}; EXPECT_NE(a.key(), b.key());
}
TEST(JitContract, GuardsReadSlots) {
  const float coef[2] = {2.5f, -0.75f};
  const Range globals[] = {{uintptr_t(coef), uintptr_t(coef + 2)}};
  struct { const float* x; float* y; int32_t n, pad; } p{nullptr, reinterpret_cast<float*>(4096), -3, 0};
  gwt::Call call(4, 32);
  call.with(p);
  gwt::FakePlan f(gwt::affine_info(), {4, 1, 1}, {32, 1, 1}, nullptr);
  f.plan.globals = globals;
  auto holds = [&](jit::Guard g) { f.variant.traits.guards = {g}; return jit::admissible(f.variant, f.plan, call.launch, nullptr); };
  EXPECT_TRUE(holds({jit::Guard::SlotEquals, 3, 0, 0x40200000}));
  EXPECT_FALSE(holds({jit::Guard::SlotEquals, 3, 0, 0x40200001}));
  EXPECT_TRUE(holds({jit::Guard::SlotInRange, 2, 0, uint64_t(-5), 7}));
  EXPECT_FALSE(holds({jit::Guard::SlotInRange, 2, 0, 0, 7}));
  EXPECT_TRUE(holds({jit::Guard::SlotAligned, 1, 0, 64}));
  EXPECT_TRUE(holds({jit::Guard::GridAtMost, 0, 0, 128}));
  EXPECT_FALSE(holds({jit::Guard::GridAtMost, 0, 0, 127}));
  EXPECT_FALSE(holds({jit::Guard::OrderFree}));
  f.variant.traits.guards = {};
  f.variant.spec.grid = {5, 0, 0};  // a constant of the code is a condition too
  EXPECT_FALSE(jit::admissible(f.variant, f.plan, call.launch, nullptr));
}
TEST(JitContract, CanonicalFormRecomputesFlags) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kBlockSumIR, ctx);
  KernelInfo info = gwt::blocksum_info();
  info.uses_barrier = info.uses_shared = false;
  auto f = jit::canonicalise(*m, &info);
  GW_SKIP_IF_STUB(f.code());
  ASSERT_TRUE(f.ok()) << f.error().detail;
  EXPECT_TRUE(info.uses_barrier); EXPECT_TRUE(info.uses_shared); EXPECT_FALSE(info.gid_only);
  EXPECT_EQ(info.slots, gwt::blocksum_info().slots);
  EXPECT_EQ(jit::verify_canonical(**f, info), nullptr);
}
TEST(JitContract, CanonicalFormListsStructFieldsAndConstantsAsSlots) {
  const std::string_view text[] = {gwt::kAffinePtx};
  auto prog = jit::Program::load(text, {});
  GW_SKIP_IF_STUB(prog.code());
  ASSERT_TRUE(prog.ok()) << prog.error().detail;
  auto k = (*prog)->kernel("affine");
  ASSERT_TRUE(k.ok()) << k.error().detail;
  const std::vector<Slot>& got = (*k)->info().slots;
  const std::vector<Slot> want = gwt::affine_info().slots;
  ASSERT_EQ(got.size(), want.size());
  for (size_t i = 0; i < got.size(); i++) {  // Int, UInt and Float are guesses; Pointer is a promise
    EXPECT_EQ(got[i].source, want[i].source); EXPECT_EQ(got[i].index, want[i].index);
    EXPECT_EQ(got[i].offset, want[i].offset); EXPECT_EQ(got[i].size, want[i].size);
    EXPECT_EQ(got[i].kind == ParamKind::Pointer, want[i].kind == ParamKind::Pointer);
  }
  EXPECT_EQ((*k)->info().globals, gwt::affine_info().globals);
  EXPECT_TRUE((*k)->info().extent_free);
  EXPECT_FALSE((*k)->info().may_spin);
}
TEST(JitContract, ClassesHaveManyGridsAndSurviveSettling) {
  const std::string_view text[] = {gwt::kSaxpyPtx};
  auto prog = jit::Program::load(text, {});
  GW_SKIP_IF_STUB(prog.code());
  ASSERT_TRUE(prog.ok()) << prog.error().detail;
  auto k = *(*prog)->kernel("saxpy");
  // Grids that change with every launch share code and tuning; the number of plans stays bounded.
  jit::PlanClass* cls = (*k->plan({4096, 1, 1}, {1, 1, 1}, 0, 0))->cls;
  bool any = false;
  for (uint32_t g = 4097; g < 8192 && !any; g++) {
    jit::LaunchPlan* p = *k->plan({g, 1, 1}, {1, 1, 1}, 0, 0);
    ASSERT_EQ(p->cls, cls);
    any = p->any_grid();
  }
  EXPECT_NE((*k->plan({1, 1, 1}, {1, 1, 1}, 0, 0))->cls, cls);
  EXPECT_NE((*k->plan({4096, 1, 1}, {1, 1, 1}, 0, GW_CONTRACT_FTZ))->cls, cls);
  EXPECT_EQ((*k->plan({4096, 1, 1}, {1, 1, 1}, 0, GW_CONTRACT_SPECTRAL))->cls, cls);  // no effect on code
  // choose() returns admissible code for every launch, whatever it has learned from the others.
  for (int i = 0; i < 40; i++) {
    gwt::Saxpy s(i % 3 ? 4100 : 4200, 1);
    if (i % 5 == 4) s.params.a = 0.5f;
    jit::LaunchPlan* p = *k->plan({s.launch.grid[0], 1, 1}, {1, 1, 1}, 0, 0);
    s.launch.plan = p;
    auto c = jit::Tuner::get().choose(*p, s.launch, nullptr);
    ASSERT_TRUE(c.ok()) << c.error().detail;
    ASSERT_GE(c->n, 1u);
    for (uint32_t v = 0; v < c->n; v++) EXPECT_TRUE(jit::admissible(*c->v[v], *p, s.launch, nullptr));
    ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(1, s.launch.nblocks), 0), GW_OK);
    const jit::Variant* v = jit::Tuner::get().pick(*c, *p, 0);
    v->blocks(&s.launch, &rt::worker_ctx(0), 0, s.launch.nblocks);
    jit::Tuner::get().report(*p, v, s.launch.nblocks, 20000000);
    s.expect_done();
  }
}
TEST(JitContract, LoadsPlansCompilesAndRuns) {
  const std::string_view text[] = {gwt::kSaxpyPtx};
  auto prog = jit::Program::load(text, {});
  GW_SKIP_IF_STUB(prog.code());
  ASSERT_TRUE(prog.ok()) << prog.error().detail;
  auto k = (*prog)->kernel("saxpy");
  ASSERT_TRUE(k.ok()) << k.error().detail;
  EXPECT_FALSE((*prog)->kernel("nope").ok());
  EXPECT_FALSE((*k)->plan({1, 1, 0}, {32, 1, 1}, 0, 0).ok());
  auto p = (*k)->plan({5, 1, 1}, {32, 1, 1}, 0, 0);
  ASSERT_TRUE(p.ok()) << p.error().detail;
  EXPECT_EQ(*p, *(*k)->plan({5, 1, 1}, {32, 1, 1}, 0, 0));
  EXPECT_EQ((*p)->info, &(*k)->info());
  gwt::Saxpy s(5, 32);
  s.launch.plan = *p;
  auto v = (*k)->ensure(**p, s.launch);
  ASSERT_TRUE(v.ok()) << v.error().detail;
  ASSERT_EQ(rt::reserve_worker_memory(0, (*v)->traits.frame_bytes(32, 5 * 32), 0), GW_OK);
  (*v)->blocks(&s.launch, &rt::worker_ctx(0), 0, 5);
  s.expect_done();
}
