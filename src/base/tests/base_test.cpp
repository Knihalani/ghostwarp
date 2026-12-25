#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

#include "base/abi.h"
#include "base/cpu.h"
#include "base/env.h"
#include "base/kernel_info.h"
#include "base/kernel_ir.h"
#include "base/status.h"

using namespace gw;

TEST(KernelIr, ParsesEveryIntrinsicFamily) {
  using namespace gw::ir;
  auto t = parse("gw.tid.y");
  EXPECT_EQ(t.id, Intr::Tid); EXPECT_EQ(t.axis, 1); EXPECT_FALSE(t.convergent);
  EXPECT_EQ(parse("gw.nctaid.z").id, Intr::Nctaid);
  EXPECT_EQ(parse("gw.barrier").id, Intr::Barrier); EXPECT_TRUE(parse("gw.barrier").convergent);
  EXPECT_EQ(parse("gw.barrier.popc").id, Intr::BarrierPopc);
  EXPECT_EQ(parse("gw.shfl.bfly").id, Intr::ShflBfly);
  EXPECT_EQ(parse("gw.vote.ballot").id, Intr::VoteBallot);
  auto r = parse("gw.redux.min.s32");
  EXPECT_EQ(r.id, Intr::Redux); EXPECT_EQ(r.op, Op::Min); EXPECT_EQ(r.ty, Ty::I32); EXPECT_TRUE(r.is_signed);
  auto d = parse("gw.rnd.fma.rz.f32");
  EXPECT_EQ(d.id, Intr::Rnd); EXPECT_EQ(d.op, Op::Fma); EXPECT_EQ(d.round, Round::Zero); EXPECT_EQ(d.ty, Ty::F32);
  auto c = parse("gw.rnd.cvt.rp.f32.u64");
  EXPECT_EQ(c.id, Intr::RndCvt); EXPECT_EQ(c.round, Round::Up); EXPECT_EQ(c.ty, Ty::F32); EXPECT_EQ(c.src, Ty::I64); EXPECT_FALSE(c.is_signed);
  EXPECT_EQ(parse("gw.approx.rsqrt.f32").fn, ApproxFn::Rsqrt);
  EXPECT_EQ(parse("gw.fmin.f16").ty, Ty::F16);
}
TEST(KernelIr, RejectsNearMisses) {
  for (const char* s : {"", "gw.", "gw.tid", "gw.tid.w", "gw.tid.x.x", "gw.barriers", "gw.redux.sub.u32", "gw.rnd.add.rn.f32", "gw.fmin.u32", "llvm.fma.f32", "__gw_expf"}) EXPECT_FALSE(ir::parse(s)) << s;
}
TEST(KernelIr, BarriersAreConvergent) {
  for (const char* s : {"gw.barrier.and", "gw.barrier.or", "gw.warp.sync"}) EXPECT_TRUE(ir::parse(s).convergent) << s;
}
TEST(Env, ParsesAndRejects) {
  Config c; std::string why;
  EXPECT_TRUE(config_set(c, "GW_MEM_LIMIT", "3G", &why)); EXPECT_EQ(c.mem_limit, 3ull << 30);
  EXPECT_TRUE(config_set(c, "GW_CONTRACT", "fma,reassoc", &why)); EXPECT_EQ(c.contract, uint32_t(GW_CONTRACT_FMA | GW_CONTRACT_REASSOC));
  EXPECT_EQ(contract_string(c.contract), "fma,reassoc"); EXPECT_EQ(contract_string(GW_CONTRACT_FTZ), "ftz"); EXPECT_EQ(contract_string(0), "exact");
  EXPECT_TRUE(config_set(c, "GW_EAGER", "1", &why)); EXPECT_TRUE(c.eager);
  EXPECT_FALSE(config_set(c, "GW_EAGER", "maybe", &why));
  EXPECT_FALSE(config_set(c, "GW_WIDTH", "300", &why));
  EXPECT_FALSE(config_set(c, "GW_THREADS", "-1", &why));
  EXPECT_FALSE(config_set(c, "GW_NO_SUCH", "1", &why));
}
TEST(Cpu, IsSane) {
  EXPECT_GE(cpu().cores, 1u); EXPECT_GT(cpu().tsc_ghz, 0.1); EXPECT_LE(isa(), cpu().best);
  uint64_t a = now_ns(); EXPECT_GE(now_ns(), a);
}
// gw_isa_sources() must not enable an instruction set that detection does not check: on a virtual machine that masks it, that is a SIGILL.
TEST(Cpu, CompilerFlagsMatchDetection) {
  auto macros = [](const std::string& flags) {
    std::set<std::string> found;
    FILE* p = popen(("echo | " GW_TEST_CXX " -x c++ -dM -E " + flags + " -").c_str(), "r");
    char line[512], name[256];
    while (p && std::fgets(line, sizeof line, p)) {
      if (std::sscanf(line, "#define %255s 1", name) == 1 && std::string_view(name).starts_with("__")) found.insert(name);
    }
    if (p) pclose(p);
    return found;
  };
  // Implied by others, or without an instruction of its own.
  const std::set<std::string> harmless = {"__EVEX256__", "__EVEX512__", "__SSE3__", "__SSSE3__", "__SSE4_1__", "__SSE4_2__", "__POPCNT__", "__CRC32__", "__XSAVE__",
                                          "__LAHF_SAHF__", "__GCC_HAVE_SYNC_COMPARE_AND_SWAP_16", "__haswell", "__haswell__", "__k8", "__k8__"};
  const std::set<std::string> plain = macros("-march=x86-64");
  ASSERT_TRUE(plain.count("__SSE2__")) << "cannot run the compiler";
  const std::pair<Isa, const char*> tiers[] = {{Isa::Avx2, GW_TEST_FLAGS_avx2}, {Isa::Avx512Base, GW_TEST_FLAGS_avx512base}, {Isa::Avx512, GW_TEST_FLAGS_avx512},
                                               {Isa::Amx, GW_TEST_FLAGS_amx}};
  for (auto [tier, flags] : tiers) {
    const std::set<std::string> on = macros(flags);
    for (const std::string& m : on) {
      if (plain.count(m) || harmless.count(m) || m.starts_with("__tune_")) continue;
      auto f = std::find_if(isa_features().begin(), isa_features().end(), [&](const IsaFeature& x) { return m == x.macro; });
      EXPECT_TRUE(f != isa_features().end() && f->tier <= tier) << flags << " enables " << m << ", which " << isa_name(tier) << " does not check";
    }
    for (const IsaFeature& f : isa_features()) {
      if (f.tier <= tier) EXPECT_TRUE(on.count(f.macro)) << isa_name(tier) << " checks " << f.macro << ", which the compiler never uses: " << flags;
    }
  }
}
TEST(Cpu, SlotsFollowCoresAndQuota) {
  const CpuCaps& c = cpu();
  EXPECT_GE(c.cores, c.physical_cores); EXPECT_GE(c.physical_cores, c.slots); EXPECT_GE(c.slots, 1u); EXPECT_GE(c.smt, 1u);
  if (c.quota > 0) EXPECT_LE(c.slots, uint32_t(c.quota) + 1);
  for (const IsaFeature& f : isa_features()) if (f.tier <= c.best) EXPECT_TRUE(f.present) << f.macro;
  EXPECT_TRUE(isa() >= Isa::Avx512 || !use_fp16());
}
TEST(KernelInfo, SlotsAndModes) {
  KernelInfo k;
  k.slots = {{Slot::Param, ParamKind::Int, 2, 0, 0}, {Slot::Const, ParamKind::UInt, 8, 0, 8}};
  const int16_t params[1] = {-2};
  const uint64_t variable[2] = {1, 99};
  const Range globals[] = {{uintptr_t(variable), uintptr_t(variable + 2)}};
  uint64_t v[2];
  load_slots(k, params, globals, v);
  EXPECT_EQ(v[0], 0xfffeu); EXPECT_EQ(sign_extend(v[0], 2), -2); EXPECT_EQ(v[1], 99u);
  EXPECT_EQ(k.mxcsr(0), 0x1f80u); EXPECT_EQ(k.mxcsr(GW_CONTRACT_FTZ), 0x9fc0u);
  k.uses_f64 = true;
  EXPECT_EQ(k.mxcsr(GW_CONTRACT_FTZ), 0x1f80u);
  EXPECT_TRUE(k.free_iteration_space());
  k.may_spin = true;
  EXPECT_FALSE(k.free_iteration_space());
}
TEST(Status, DetailIsPerThreadAndExpectedCarriesErrors) {
  Expected<int> e = not_implemented("x");
  EXPECT_FALSE(e.ok()); EXPECT_EQ(set_error(e.error()), GW_ERROR_NOT_IMPLEMENTED); EXPECT_EQ(error_detail(), "x is not implemented");
  Expected<int> v = 3; ASSERT_TRUE(v.ok()); EXPECT_EQ(*v, 3);
}
TEST(Hash, DependsOnEveryByte) {
  char b[13] = "abcdefghijkl"; uint64_t h = hash_bytes(b, 12);
  for (int i = 0; i < 12; i++) { b[i] ^= 1; EXPECT_NE(hash_bytes(b, 12), h); b[i] ^= 1; }
  EXPECT_NE(hash_bytes(b, 11), h); EXPECT_EQ(hash_bytes(b, 12), h);
}
