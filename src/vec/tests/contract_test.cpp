#include <immintrin.h>

#include <algorithm>
#include <cstring>
#include <numeric>

#include "runtime/pool.h"
#include "support/backend_check.h"
#include "support/fake_plan.h"
#include "support/samples.h"
#include "vec/vec.h"

using namespace gw;

namespace {
void check_saxpy(const jit::Backend& be) {
  for (uint32_t block : {1u, 7u, 32u, 64u}) {
    jit::CompileSpec spec;
    spec.backend = be.id();
    spec.isa = isa();
    auto c = gwt::compile(be, gwt::kSaxpyIR, gwt::saxpy_info(), spec);
    GW_SKIP_IF_STUB(c.code());
    ASSERT_TRUE(c.ok()) << c.error().detail;
    gwt::Saxpy s(5, block);
    ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(block, 6 * block), 0), GW_OK);
    c->blocks(&s.launch, &rt::worker_ctx(0), 0, 2);  // any split of the block range must work
    c->blocks(&s.launch, &rt::worker_ctx(0), 2, 5);
    s.expect_done();
  }
}
void check_blocksum(const jit::Backend& be) {
  for (uint32_t block : {1u, 5u, 32u, 64u}) {
    jit::CompileSpec spec;
    spec.backend = be.id();
    spec.isa = isa();
    auto c = gwt::compile(be, gwt::kBlockSumIR, gwt::blocksum_info(), spec);
    GW_SKIP_IF_STUB(c.code());
    ASSERT_TRUE(c.ok()) << c.error().detail;
    std::vector<int32_t> in(6 * block), out(6, -1);
    std::iota(in.begin(), in.end(), 1);
    struct alignas(64) { int32_t* out; const int32_t* in; char tail[112]; } params{out.data(), in.data(), {}};
    GwLaunch l;
    l.params = &params; l.grid[0] = 6; l.block[0] = block; l.nblocks = 6; l.threads_per_block = block; l.shared_bytes = 256;
    ASSERT_EQ(rt::reserve_worker_memory(256, c->frame_bytes(block, 6 * block), 0), GW_OK);
    c->blocks(&l, &rt::worker_ctx(0), 0, 6);
    for (uint32_t b = 0; b < 6; b++) EXPECT_EQ(out[b], int32_t(block * (2 * b * block + block + 1) / 2)) << "block " << b << " of " << block;
  }
}

// Pointers in a struct and constants in a module variable, through every entry the back end offers.
void check_affine(const jit::Backend& be) {
  float coef[2] = {2.5f, -0.75f};
  const gwt::Symbol symbols[] = {{"coef", coef}};
  jit::CompileSpec spec;
  spec.backend = be.id();
  spec.isa = isa();
  spec.entries = jit::kBlocks | jit::kBox | jit::kInline;
  spec.inline_budget = 100000;
  auto c = gwt::compile(be, gwt::kAffineIR, gwt::affine_info(), spec, symbols);
  GW_SKIP_IF_STUB(c.code());
  ASSERT_TRUE(c.ok()) << c.error().detail;
  ASSERT_NE(c->box, nullptr);
  constexpr uint32_t kGrid = 5, kBlock = 32, kThreads = kGrid * kBlock;
  std::vector<float> x(kThreads), y(kThreads);
  std::iota(x.begin(), x.end(), -20.0f);
  struct { const float* x; float* y; int32_t n, pad; } p{x.data(), y.data(), int32_t(kThreads) - 3, 0};
  gwt::Call call(kGrid, kBlock);
  call.with(p);
  ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(kBlock, kThreads), 0), GW_OK);
  auto check = [&](const char* entry) {
    for (uint32_t i = 0; i < kThreads; i++) ASSERT_EQ(y[i], int32_t(i) < p.n ? x[i] * 2.5f - 0.75f : -1.0f) << entry << " " << i;
    std::fill(y.begin(), y.end(), -1.0f);
  };
  std::fill(y.begin(), y.end(), -1.0f);
  c->blocks(&call.launch, &rt::worker_ctx(0), 0, kGrid);
  check("blocks");
  const GwBox boxes[] = {{{0, 0, 0}, {37, 1, 1}}, {{37, 0, 0}, {38, 1, 1}}, {{38, 0, 0}, {kThreads, 1, 1}}};  // edges have nothing to do with blocks
  for (const GwBox& b : boxes) c->box(&call.launch, &rt::worker_ctx(0), &b);
  check("box");
  if (c->inlined) {
    gwt::FakePlan f(gwt::affine_info(), {kGrid, 1, 1}, {kBlock, 1, 1}, c->blocks);
    void* args[] = {&p};
    ASSERT_EQ(c->inlined(args, &f.plan.fast), 1);
    check("inline");
  }
}

// One call of vprintf per active thread, in thread order, each with its own contiguous arguments.
std::vector<int32_t>& heard() { static std::vector<int32_t> v; return v; }
int hear(const char*, const int32_t* args) { heard().push_back(args[0]); EXPECT_EQ(args[1], 77); return 2; }
void check_tell(const jit::Backend& be) {
  jit::CompileSpec spec;
  spec.backend = be.id();
  spec.isa = isa();
  const char format[8] = "";
  const gwt::Symbol symbols[] = {{"tell_format", format}, {"gw_rt_vprintf", reinterpret_cast<const void*>(&hear)}};
  auto c = gwt::compile(be, gwt::kTellIR, gwt::tell_info(), spec, symbols);
  GW_SKIP_IF_STUB(c.code());
  ASSERT_TRUE(c.ok()) << c.error().detail;
  EXPECT_EQ(c->inlined, nullptr);
  gwt::Call call(1, 40);
  call.with(int32_t(77));
  ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(40, 40), 0), GW_OK);
  heard().clear();
  c->blocks(&call.launch, &rt::worker_ctx(0), 0, 1);
  std::vector<int32_t> want;
  for (int32_t i = 0; i < 40; i++) if (i % 3 != 1) want.push_back(i);
  EXPECT_EQ(heard(), want);
}

// Threads that wait for each other: hangs (and runs into the test's time limit) if lanes stay in lockstep. A refusal is an answer, except from `scalar`.
void check_locked(const jit::Backend& be, bool may_refuse) {
  jit::CompileSpec spec;
  spec.backend = be.id();
  spec.isa = isa();
  const gwt::Symbol symbols[] = {{"gw_rt_spin", reinterpret_cast<const void*>(&gw_rt_spin)}};
  auto c = gwt::compile(be, gwt::kLockedIR, gwt::locked_info(), spec, symbols);
  GW_SKIP_IF_STUB(c.code());
  if (may_refuse && c.code() == GW_ERROR_NOT_SUPPORTED) return;
  ASSERT_TRUE(c.ok()) << c.error().detail;
  int32_t lock = 0, count = 0;
  gwt::Call call(3, 64);
  call.with(&lock, &count);
  ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(64, 3 * 64), 0), GW_OK);
  c->blocks(&call.launch, &rt::worker_ctx(0), 0, 3);
  EXPECT_EQ(count, 3 * 64);
  EXPECT_EQ(lock, 0);
}

// The inline entry computes what a region computes, denormals included, with and without the ftz contract, and leaves MXCSR alone.
void check_denormals(const jit::Backend& be) {
  for (uint32_t contract : {0u, uint32_t(GW_CONTRACT_FTZ)}) {
    jit::CompileSpec spec;
    spec.backend = be.id();
    spec.isa = isa();
    spec.entries = jit::kBlocks | jit::kInline;
    spec.contract = contract;
    spec.inline_budget = 100000;
    auto c = gwt::compile(be, gwt::kSaxpyIR, gwt::saxpy_info(), spec);
    GW_SKIP_IF_STUB(c.code());
    ASSERT_TRUE(c.ok()) << c.error().detail;
    if (!c->inlined) return;
    gwt::Saxpy a(2, 32), b(2, 32);
    for (gwt::Saxpy* s : {&a, &b}) {
      for (size_t i = 0; i < s->x.size(); i++) { s->x[i] = float(i) * 1e-39f; s->y[i] = 1e-41f; }
    }
    gwt::FakePlan f(gwt::saxpy_info(), {2, 1, 1}, {32, 1, 1}, c->blocks);
    ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(32, 64), 0), GW_OK);
    struct Run { GwBlocksFn fn; const GwLaunch* launch; } run{c->blocks, &a.launch};
    rt::RegionOptions opt;
    opt.mxcsr = f.info.mxcsr(contract);
    rt::run_inline(1, [](void* p, uint32_t, uint32_t, uint32_t slot) {
      static_cast<Run*>(p)->fn(static_cast<Run*>(p)->launch, &rt::worker_ctx(slot), 0, 2);
    }, &run, opt);
    const uint32_t before = _mm_getcsr();
    void* args[] = {&b.params.n, &b.params.y, &b.params.x, &b.params.a};
    ASSERT_EQ(c->inlined(args, &f.plan.fast), 1);
    EXPECT_EQ(_mm_getcsr() & ~0x3fu, before & ~0x3fu);
    EXPECT_EQ(std::memcmp(a.y.data(), b.y.data(), a.y.size() * 4), 0) << "contract " << contract;
  }
}
}  // namespace

TEST(VecContract, WfvSaxpy) { check_saxpy(*vec::make_wfv_backend()); }
TEST(VecContract, WfvBarrier) { check_blocksum(*vec::make_wfv_backend()); }
TEST(VecContract, ScalarSaxpy) { check_saxpy(*vec::make_scalar_backend()); }
TEST(VecContract, ScalarBarrier) { check_blocksum(*vec::make_scalar_backend()); }
TEST(VecContract, WfvStructAndConstants) { check_affine(*vec::make_wfv_backend()); }
TEST(VecContract, ScalarStructAndConstants) { check_affine(*vec::make_scalar_backend()); }
TEST(VecContract, WfvPrintf) { check_tell(*vec::make_wfv_backend()); }
TEST(VecContract, ScalarPrintf) { check_tell(*vec::make_scalar_backend()); }
TEST(VecContract, WfvSpinLock) { check_locked(*vec::make_wfv_backend(), true); }
TEST(VecContract, ScalarSpinLock) { check_locked(*vec::make_scalar_backend(), false); }
TEST(VecContract, WfvDenormals) { check_denormals(*vec::make_wfv_backend()); }
TEST(VecContract, ScalarDenormals) { check_denormals(*vec::make_scalar_backend()); }
