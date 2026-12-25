// fuzz_test.cpp - random kernels: every tile, width and instruction set must give the bits of the reference, in which every GPU thread is an OS thread.
//
// To hunt for bugs:  GW_FUZZ_SEED=1000 GW_FUZZ_COUNT=500 test_vec_fuzz --gtest_filter='*Barriers*'
// To look at one:    GW_FUZZ_SEED=1234 GW_FUZZ_COUNT=1 GW_FUZZ_SPECS=99 GW_FUZZ_PRINT=1 ...
#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>

#include "run_kernel.h"

namespace gw::vec {
namespace {

int setting(const char* name, int otherwise) {
  const char* s = std::getenv(name);
  return s ? std::atoi(s) : otherwise;
}

struct Launch { Dim3 grid, block; };
const Launch kLaunches[] = {{{2, 1, 1}, {64, 1, 1}}, {{1, 2, 1}, {7, 5, 2}}, {{2, 2, 1}, {16, 4, 1}}, {{3, 1, 1}, {5, 1, 1}}, {{1, 1, 2}, {33, 3, 1}}, {{2, 3, 1}, {8, 8, 1}},
                            {{1, 1, 1}, {100, 1, 1}}, {{2, 2, 2}, {4, 3, 2}}};
const Launch kLinear[] = {{{4, 1, 1}, {64, 1, 1}}, {{1, 1, 1}, {100, 1, 1}}, {{31, 1, 1}, {9, 1, 1}}};

void compare(const Features& features, int count, bool with_reference = true) {
  const int first = setting("GW_FUZZ_SEED", 1);
  count = setting("GW_FUZZ_COUNT", count);
  for (int seed = first; seed < first + count; seed++) {
    Features now = features;
    now.linear_index = features.gid_only && seed % 2;
    now.statements = 3 + seed % 5;  // small kernels are quick, and find as many bugs as large ones
    const RandomKernel k = random_kernel(uint64_t(seed), now);
    if (setting("GW_FUZZ_PRINT", 0)) std::printf("%s\n", k.ir.c_str());
    const Launch& l = now.linear_index ? kLinear[size_t(seed) % std::size(kLinear)] : kLaunches[size_t(seed) % std::size(kLaunches)];
    SCOPED_TRACE("seed " + std::to_string(seed) + " block " + std::to_string(l.block.x) + "x" + std::to_string(l.block.y) + "x" + std::to_string(l.block.z));
    expect_same_everywhere(k, l.grid, l.block, uint64_t(seed), with_reference, size_t(setting("GW_FUZZ_SPECS", 2)));
    if (testing::Test::HasFailure() && !setting("GW_FUZZ_ALL", 0)) return;
  }
}

TEST(Fuzz, FreeThreads) { compare({}, 8); }
TEST(Fuzz, GlobalIdOnly) { compare({.gid_only = true}, 8); }
TEST(Fuzz, PrivateArraysAndAtomics) { compare({.gid_only = true, .atomics = true, .private_arrays = true}, 6); }
TEST(Fuzz, Irreducible) { compare({.irreducible = true}, 6); }
TEST(Fuzz, Barriers) { compare({.barriers = true, .private_arrays = true}, 8); }
// The scalar back end is the measure here: the reference knows no warps.
TEST(Fuzz, WarpOps) { compare({.warp_ops = true}, 6, false); }
TEST(Fuzz, WarpOpsAndBarriers) { compare({.barriers = true, .warp_ops = true}, 6, false); }
TEST(Fuzz, DivergentBarriers) { compare({.barriers = true, .divergent_barriers = true, .atomics = true}, 8); }

}  // namespace
}  // namespace gw::vec
