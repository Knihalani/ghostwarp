#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <string>

#include "analysis/summary.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::analysis;

// Stands in for the arena: pretends that every pointer is in the middle of a 2 MB allocation.
namespace { Range everything(uintptr_t p) { return {p - (1 << 20), p + (1 << 20)}; } }

TEST(AnalysisContract, SaxpyFootprint) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kSaxpyIR, ctx);
  const KernelInfo info = gwt::saxpy_info();
  const KernelSummary s = summarise(*m->getFunction("saxpy"), info);
  if (!s.footprint.known) GTEST_SKIP() << "not implemented yet: summarise";
  ASSERT_EQ(s.footprint.accesses.size(), 3u);
  gwt::Saxpy run(4, 32);
  ConcreteFootprint f;
  concretise_once(s.footprint, info, run.launch, {}, everything, &f);
  ASSERT_TRUE(f.known);
  EXPECT_TRUE(f.order_free);
  ASSERT_EQ(f.writes.size(), 1u);
  EXPECT_EQ(f.writes[0], (Range{uintptr_t(run.y.data()), uintptr_t(run.y.data() + run.params.n)}));
  for (const ConcreteAccess& a : f.accesses) {
    EXPECT_TRUE(a.gid_affine); EXPECT_TRUE(a.exact);
    EXPECT_EQ(a.tid_stride[0], 4); EXPECT_EQ(a.block_stride[0], 128);
    EXPECT_EQ(a.guard.hi[0], uint32_t(run.params.n));
  }
  EXPECT_TRUE(conflict(f, f));
  EXPECT_EQ(s.rebasable, (std::vector<uint8_t>{0, 1, 1, 0}));

  // The short cut for the direct path agrees, also for a plan that leaves the grid open.
  uint64_t slots[4];
  load_slots(info, run.launch.params, {}, slots);
  for (Dim3 grid : {Dim3{4, 1, 1}, Dim3{0, 0, 0}}) {
    const auto plan = bind(s.footprint, s.cost, info, grid, {32, 1, 1}, 0);
    Range out[4];
    ASSERT_EQ(write_hulls(*plan, {slots, {}, {4, 1, 1}}, everything, out, 4), 1);
    EXPECT_EQ(out[0], f.writes[0]);
    EXPECT_GT(launch_cost(*plan, {slots, {}, {4, 1, 1}}), 0);
  }
}
// A kernel that looks at a pointer's value would notice if the planner moved the buffer.
TEST(AnalysisContract, ComparedPointersAreNotRebasable) {
  std::string ir(gwt::kSaxpyIR);
  const std::string_view test = "  %in = icmp slt i32 %i, %n\n";
  const size_t at = ir.find(test);
  ASSERT_NE(at, ir.npos);
  ir.replace(at, test.size(), "  %less = icmp slt i32 %i, %n\n  %below = icmp ult i64 %y, %x\n  %in = and i1 %less, %below\n");
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(ir, ctx);
  const KernelSummary s = summarise(*m->getFunction("saxpy"), gwt::saxpy_info());
  EXPECT_EQ(s.rebasable, (std::vector<uint8_t>{0, 0, 0, 0}));
}
// Pointers inside a struct, constants in a module variable: everything a footprint says is in terms of slots.
TEST(AnalysisContract, StructAndConstantSlots) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kAffineIR, ctx);
  const KernelInfo info = gwt::affine_info();
  const KernelSummary s = summarise(*m->getFunction("affine"), info);
  if (!s.footprint.known) GTEST_SKIP() << "not implemented yet: summarise";
  float coef[2] = {2, 3};
  std::vector<float> x(256), y(256);
  struct { const float* x; float* y; int32_t n, pad; } p{x.data(), y.data(), 100, 0};
  gwt::Call call(4, 32);
  call.with(p);
  const Range globals[] = {{uintptr_t(coef), uintptr_t(coef + 2)}};
  ConcreteFootprint f;
  concretise_once(s.footprint, info, call.launch, globals, everything, &f);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{{uintptr_t(y.data()), uintptr_t(y.data() + 100)}}));
  // The constants are reads: a copy to the variable must conflict with this launch.
  EXPECT_TRUE(std::any_of(f.reads.begin(), f.reads.end(), [&](Range r) { return r.contains(globals[0]); }));
}
// No dependence gets lost when a pointer is in no allocation, or is an end pointer.
TEST(AnalysisContract, UnknownAndEndPointers) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kSaxpyIR, ctx);
  const KernelInfo info = gwt::saxpy_info();
  const KernelSummary s = summarise(*m->getFunction("saxpy"), info);
  if (!s.footprint.known) GTEST_SKIP() << "not implemented yet: summarise";
  gwt::Saxpy run(4, 32);
  const Range y{uintptr_t(run.y.data()), uintptr_t(run.y.data() + run.params.n)};
  ConcreteFootprint f;
  concretise_once(s.footprint, info, run.launch, {}, [](uintptr_t) { return Range{}; }, &f);
  EXPECT_TRUE(!f.known || f.writes == std::vector<Range>{y});
  // An allocation that ends where the root points: the access is outside of it, and still must not vanish.
  static uintptr_t end;
  end = uintptr_t(run.y.data());
  concretise_once(s.footprint, info, run.launch, {}, [](uintptr_t p) { return p < end && p >= end - 64 ? Range{end - 64, end} : Range{}; }, &f);
  EXPECT_TRUE(!f.known || (!f.writes.empty() && f.writes.back().contains(y)));
}
TEST(AnalysisContract, EncodingRoundTrips) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kSaxpyIR, ctx);
  const KernelSummary s = summarise(*m->getFunction("saxpy"), gwt::saxpy_info());
  std::vector<int64_t> a, b;
  encode(s, &a);
  if (a.empty()) GTEST_SKIP() << "not implemented yet: encode";
  const int64_t* p = a.data();
  KernelSummary t;
  ASSERT_TRUE(decode(&p, a.data() + a.size(), &t));
  EXPECT_EQ(p, a.data() + a.size());
  encode(t, &b);
  EXPECT_EQ(a, b);
}
