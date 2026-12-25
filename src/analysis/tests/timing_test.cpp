// Times of the per-launch functions, for hand use:
//   tools/cpu-lock exclusive build/release/tests/test_footprint --gtest_also_run_disabled_tests --gtest_filter='*Timing*'
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <chrono>

#include "analysis/summary.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::analysis;

namespace {

// As good as a real arena look-up when it hits: one comparison per root.
Range everything(uintptr_t p) { return {p & ~uintptr_t(0xffffff), (p & ~uintptr_t(0xffffff)) + (4ull << 24)}; }

// Best of 20 samples, in nanoseconds per call.
template <class F> double nanoseconds(F f) {
  constexpr int kCalls = 20000;
  double best = 1e9;
  for (int sample = 0; sample < 20; sample++) {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kCalls; i++) f(i);
    best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / kCalls);
  }
  return best;
}
void time_kernel(const char* name, std::string_view ir, const KernelInfo& info, const GwLaunch& launch, std::span<const Range> globals) {
  llvm::LLVMContext ctx;
  const auto m = gwt::parse_ir(ir, ctx);
  const KernelSummary s = summarise(*m->getFunction(info.name), info);
  uint64_t slots[2][16];
  for (auto& values : slots) load_slots(info, launch.params, globals, values);
  for (size_t i = 0; i < info.slots.size(); i++)
    if (info.slots[i].kind == ParamKind::Pointer) slots[1][i] += 64;     // launches differ, as in a real program
  const Dim3 grid(launch.grid[0], launch.grid[1], launch.grid[2]), block(launch.block[0], launch.block[1], launch.block[2]);
  const auto fixed = bind(s.footprint, s.cost, info, grid, block, 0), open = bind(s.footprint, s.cost, info, {0, 0, 0}, block, 0);
  const auto values = [&](int i) { return LaunchValues{slots[i & 1], globals, grid}; };
  ConcreteFootprint f;
  Range out[8];
  double sum = 0;
  const double a = nanoseconds([&](int i) { concretise(*fixed, values(i), everything, &f); }), b = nanoseconds([&](int i) { concretise(*open, values(i), everything, &f); });
  const double w = nanoseconds([&](int i) { sum += write_hulls(*fixed, values(i), everything, out, 8); }), c = nanoseconds([&](int i) { sum += launch_cost(*fixed, values(i)); });
  std::printf("%-10s %zu accesses: concretise %.0f ns, with an open grid %.0f ns; write_hulls %.0f ns; launch_cost %.1f ns%s\n", name, f.accesses.size(), a, b, w, c, sum == 0.5 ? "!" : "");
}

}  // namespace

TEST(Timing, DISABLED_PerLaunch) {
  const gwt::Saxpy saxpy(4, 32);
  time_kernel("saxpy", gwt::kSaxpyIR, gwt::saxpy_info(), saxpy.launch, {});
  gwt::Call blocksum(16, 64);
  blocksum.with(uint64_t(0x200000000000), uint64_t(0x100000000000));
  time_kernel("blocksum", gwt::kBlockSumIR, gwt::blocksum_info(), blocksum.launch, {});
  float coef[2] = {2, 3};
  const Range globals[] = {{uintptr_t(coef), uintptr_t(coef + 2)}};
  struct { uint64_t x, y; int32_t n, pad; } p{0x100000000000, 0x200000000000, 100, 0};
  gwt::Call affine(4, 32);
  affine.with(p);
  time_kernel("affine", gwt::kAffineIR, gwt::affine_info(), affine.launch, globals);
}
