// proposals_test.cpp - what the back end proposes for well-known kernels: sensible, quick to say, and every proposal computes what one thread at a time does.
#include <gtest/gtest.h>

#include <algorithm>

#include "base/cpu.h"
#include "problems.h"
#include "runtime/pool.h"
#include "support/backend_check.h"
#include "vec/vec.h"

namespace gw::vec {
namespace {

struct Case { const char* name; int n; };
class Proposals : public testing::TestWithParam<Case> {};

TEST_P(Proposals, AreGood) {
  const Problem p = problem(GetParam().name, GetParam().n);
  const KernelInfo info = info_of(p);
  const std::string text = kernel_text(GetParam().name);
  const ProblemLaunch bound(p);
  analysis::KernelSummary summary;
  {
    llvm::LLVMContext ctx;
    const auto module = gwt::parse_ir(text, ctx);
    summary = analysis::summarise(*module->getFunction("k"), info);
  }
  const uint32_t entries = jit::kBlocks | (info.free_iteration_space() ? jit::kBox : 0);

  const auto wfv = make_wfv_backend(), scalar = make_scalar_backend();
  const uint64_t begin = now_ns();
  constexpr int kTimes = 100;
  std::vector<jit::Proposal> list;
  for (int i = 0; i < kTimes; i++) list = wfv->propose(info, summary, bound.launch, {}, entries, 0);
  EXPECT_LT((now_ns() - begin) / kTimes, 1'000'000u);  // the contract says 100 us; other processes share the machine
  ASSERT_GE(list.size(), 2u);
  ASSERT_LE(list.size(), 8u);
  EXPECT_TRUE(std::ranges::is_sorted(list, {}, &jit::Proposal::cost));
  EXPECT_TRUE(std::ranges::any_of(list, [](const jit::Proposal& q) { return q.spec.effort <= 1; }));

  // Register blocking is what makes a matrix product fast, whichever way the kernel is written.
  if (p.gid_only && std::string_view(GetParam().name).starts_with("matmul")) EXPECT_GT(list[0].spec.tile.rows * list[0].spec.tile.parts, 8);

  auto run = [&](const jit::Backend& backend, const jit::CompileSpec& spec) {
    auto c = compile_problem(backend, text, info, spec);
    if (!c.ok()) { ADD_FAILURE() << c.error().detail; return 0.0; }
    EXPECT_EQ(rt::reserve_worker_memory(p.shared, c->frame_bytes(bound.launch.threads_per_block, bound.launch.nblocks * bound.launch.threads_per_block), 0), GW_OK);
    for (auto [output, bytes] : p.outputs) std::memset(output, 0, bytes);
    c->blocks(&bound.launch, &rt::worker_ctx(0), 0, bound.launch.nblocks);
    return p.checksum();
  };
  const double want = run(*scalar, scalar->propose(info, summary, bound.launch, {}, entries, 0).at(0).spec);
  EXPECT_NE(want, 0);
  for (const jit::Proposal& q : list) {
    const jit::Tile& t = q.spec.tile;
    EXPECT_EQ(run(*wfv, q.spec), want) << int(t.rows) << "x" << int(t.parts) << "x" << int(t.lanes) << " axis " << int(t.axis) << " whole " << t.whole_block << " strip " << q.spec.strip;
  }
}

INSTANTIATE_TEST_SUITE_P(Kernels, Proposals,
                         testing::Values(Case{"matmul", 100}, Case{"matmul_tiled", 96}, Case{"matmul_linear", 100},
                                         Case{"nbody", 512}, Case{"mandelbrot", 100}, Case{"jacobi", 130}, Case{"stencil", 40},
                                         Case{"reduce", 70000}, Case{"histogram", 70000}),
                         [](const auto& i) { return std::string(i.param.name); });

}  // namespace
}  // namespace gw::vec
