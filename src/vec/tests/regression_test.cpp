// regression_test.cpp - kernels on which a prototype was wrong. They are kept as LLVM IR in tests/kernels, with the story at the top of each file.
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <sstream>

#include "run_kernel.h"
#include "vec/compile.h"
#include "vec/vec.h"

namespace gw::vec {
namespace {

RandomKernel load(const std::string& name, const Features& features) {
  std::ifstream file(std::string(GW_VEC_TEST_KERNELS "/") + name + ".ll");
  std::stringstream text;
  text << file.rdbuf();
  EXPECT_FALSE(text.str().empty()) << name;
  return {text.str(), signature_info(features)};
}

TEST(Regression, BarrierSkippedBySome) {
  RandomKernel k = load("barrier_skipped_by_some", {.barriers = true, .atomics = true});
  k.info.uses_shared = true;
  k.info.static_shared = 32768;  // the kernel uses the bytes from 24576 on
  for (uint64_t seed = 1; seed <= 3; seed++) expect_same_everywhere(k, {7, 1, 1}, {7, 5, 2}, seed, true, 2);
}

TEST(Regression, PrivateArrayEarlyReturn) {
  const RandomKernel k = load("private_array_early_return", {.atomics = true});
  for (uint64_t seed = 1; seed <= 3; seed++) expect_same_everywhere(k, {7, 1, 1}, {128, 1, 1}, seed, true, 2);
}

TEST(Regression, BarrierLoopAfterReturn) {
  RandomKernel k = load("barrier_loop_after_return", {.barriers = true});
  k.info.uses_shared = true;
  k.info.static_shared = 4096;
  for (uint64_t seed = 1; seed <= 2; seed++) expect_same_everywhere(k, {3, 1, 1}, {seed == 1 ? 40u : 33u, 1, 1}, seed, true, 2);
}

TEST(Regression, LoopEntryBecomesJoin) {
  RandomKernel k = load("loop_entry_becomes_join", {.barriers = true});
  k.info.uses_shared = true;
  k.info.static_shared = 4096;
  for (uint64_t seed = 1; seed <= 2; seed++) expect_same_everywhere(k, {3, 1, 1}, {seed == 1 ? 128u : 33u, 1, 1}, seed, true, 2);
}

TEST(Regression, DivisorZeroInIdleLane) {
  RandomKernel k = load("divisor_zero_in_idle_lane", {.barriers = true});
  k.info.uses_shared = true;
  k.info.static_shared = 4096;
  for (uint64_t seed = 1; seed <= 2; seed++) expect_same_everywhere(k, {5, 1, 1}, {seed == 1 ? 14u : 16u, 1, 1}, seed, true, 100);
}

// Threads take pieces of a buffer with an atomic counter. The order is free, but the pieces must be disjoint and without gaps.
TEST(Regression, AppendBuffer) {
  const RandomKernel k = load("append_buffer", {.gid_only = true, .atomics = true});
  const Dim3 grid{5, 1, 1}, block{37, 1, 1};
  KernelRun runner(k, grid, block, 3);
  std::vector<int> want;
  int total = 0;
  for (int g = 0; g < 5 * 37; g++) if (runner.in()[size_t(g)] & 1) want.push_back(g), total += 1 + (g & 3);
  auto check = [&](const jit::Backend& backend, const jit::CompileSpec& spec, Through how) {
    std::string error;
    const Outputs o = runner.run(backend, spec, how, &error);
    ASSERT_EQ(error, "") << describe(spec);
    std::vector<int> got;
    for (size_t at = 0; at < o.out.size() && o.out[at] >= 0; at += 1 + size_t(o.out[at] & 3)) got.push_back(o.out[at]);
    std::ranges::sort(got);
    EXPECT_EQ(got, want) << describe(spec);
    EXPECT_EQ(o.cnt[0], total) << describe(spec);
  };
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  check(*make_scalar_backend(), one, Through::Blocks);
  for (const jit::CompileSpec& spec : all_specs(k, block)) {
    check(*make_wfv_backend(), spec, Through::Box);
    check(*make_wfv_backend(), spec, Through::Threads);
  }
}

// Whatever the tile and the entry, the message names the thread that has trapped.
TEST(Regression, OneThreadTraps) {
  const RandomKernel k = load("one_thread_traps", {.gid_only = true});
  const Dim3 grid{3, 2, 1}, block{8, 5, 1};
  KernelRun runner(k, grid, block, 1);
  auto check = [&](const jit::Backend& backend, const jit::CompileSpec& spec, Through how) {
    std::string error;
    runner.run(backend, spec, how, &error);
    EXPECT_EQ(error, "trap " + std::to_string(int(GW_ERROR_LAUNCH_FAILURE))) << describe(spec);
    EXPECT_EQ(trapped_thread(), 1u * 40 + 3 * 8 + 5) << describe(spec) << " through " << int(how);  // block (1, 0), thread (5, 3)
  };
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  one.entries = jit::kBlocks | jit::kThreads;
  check(*make_scalar_backend(), one, Through::Blocks);
  check(*make_scalar_backend(), one, Through::Threads);
  for (const jit::CompileSpec& spec : all_specs(k, block)) {
    check(*make_wfv_backend(), spec, Through::Box);
    check(*make_wfv_backend(), spec, Through::Threads);
  }
}

TEST(Regression, AddressSpaces) {
  RandomKernel k = load("address_spaces", {});
  k.info.uses_shared = true;
  k.info.static_shared = 4096;
  KernelRun runner(k, {3, 1, 1}, {35, 1, 1}, 1);
  auto check = [&](const jit::Backend& backend, const jit::CompileSpec& spec) {
    std::string error;
    const Outputs o = runner.run(backend, spec, Through::Blocks, &error);
    ASSERT_EQ(error, "") << describe(spec);
    for (int g = 0; g < 3 * 35; g++) ASSERT_EQ(o.out[size_t(4 * g)], g % 3 == 0 ? 4 : g % 3 == 1 ? 1 : 2) << "thread " << g << ", " << describe(spec);
  };
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  check(*make_scalar_backend(), one);
  for (const jit::CompileSpec& spec : all_specs(k, {35, 1, 1})) check(*make_wfv_backend(), spec);
}

// Kernels that find their row and column themselves, for widths of all kinds: known and unknown, longer than the launch, shorter than a register, negative.
TEST(Regression, LinearIndex) {
  const RandomKernel pattern = load("linear_index", {.gid_only = true});
  const Dim3 grid{9, 2, 1}, block{67, 1, 1};
  int number = 0;
  for (const char* width : {"add i32 %n, 0", "sub i32 0, %n", "sub i32 %n, 40", "mul i32 %n, 50", "add i32 0, 37", "add i32 0, 64", "and i32 %n, 7"}) {
    RandomKernel k = pattern;
    k.ir.replace(k.ir.find("WIDTH\n"), 5, width);
    KernelRun runner(k, grid, block, uint64_t(++number));
    std::string error;
    jit::CompileSpec one;
    one.backend = jit::BackendId::Scalar;
    one.isa = isa();
    one.tile = {1, 1, 1, 0, 1, false};
    const Outputs want = runner.run(*make_scalar_backend(), one, Through::Blocks, &error);
    ASSERT_EQ(error, "");
    std::vector<jit::CompileSpec> specs = all_specs(k, block);
    std::rotate(specs.begin(), specs.begin() + number % std::ptrdiff_t(specs.size()), specs.end());
    specs.resize(3);
    for (jit::CompileSpec& spec : specs) {
      spec.loop_mode = kSplitRows;
      if (number % 2) spec.guards = runner.guards();
      const Outputs got = runner.run(*make_wfv_backend(), spec, Through::Box, &error);
      EXPECT_EQ(error, "") << width << ", " << describe(spec);
      EXPECT_EQ(got.difference(want), "") << width << ", " << describe(spec);
    }
  }
}

// To reduce a kernel that goes wrong: GW_VEC_KERNEL=file.ll [GW_VEC_BLOCK=35 GW_VEC_SEED=1 GW_VEC_SPEC=0] test_vec_regression --gtest_filter=*KernelFromFile
// passes if the kernel shows the bug: two runs of the reference agree with each other and with the scalar back end, but not with the vectorised code.
TEST(Regression, KernelFromFile) {
  const char* path = std::getenv("GW_VEC_KERNEL");
  if (!path) return;
  auto setting = [](const char* name, int otherwise) { const char* s = std::getenv(name); return s ? std::atoi(s) : otherwise; };
  std::ifstream file(path);
  std::stringstream text;
  text << file.rdbuf();
  RandomKernel k{text.str(), signature_info({.barriers = true, .atomics = true})};
  k.info.static_shared = 32768;
  const Dim3 grid{uint32_t(setting("GW_VEC_GRID", 1)), 1, 1}, block{uint32_t(setting("GW_VEC_BLOCK", 35)), 1, 1};
  KernelRun runner(k, grid, block, uint64_t(setting("GW_VEC_SEED", 1)));
  const Outputs want = runner.reference();
  ASSERT_EQ(runner.reference().difference(want), "");
  std::string error;
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  ASSERT_EQ(runner.run(*make_scalar_backend(), one, Through::Blocks, &error).difference(want), "") << error;
  ASSERT_EQ(error, "");
  const std::string wrong = runner.run(*make_wfv_backend(), all_specs(k, block)[size_t(setting("GW_VEC_SPEC", 0))], Through::Blocks, &error).difference(want);
  ASSERT_EQ(error, "");
  ASSERT_NE(wrong, "");
  std::printf("%s\n", wrong.c_str());
}

// Threads that wait at different barriers wait forever. That must end the launch, not hang and not go on.
TEST(Regression, StuckAtDifferentBarriers) {
  const RandomKernel k = load("stuck_at_different_barriers", {.barriers = true});
  const Dim3 grid{2, 1, 1}, block{40, 1, 1};
  KernelRun runner(k, grid, block, 1);
  auto expect_trap = [&](const jit::Backend& backend, const jit::CompileSpec& spec) {
    std::string error;
    runner.run(backend, spec, Through::Blocks, &error);
    EXPECT_EQ(error, "trap " + std::to_string(int(GW_ERROR_LAUNCH_FAILURE))) << describe(spec);
  };
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  expect_trap(*make_scalar_backend(), one);
  for (const jit::CompileSpec& spec : all_specs(k, block)) expect_trap(*make_wfv_backend(), spec);
}

}  // namespace
}  // namespace gw::vec
