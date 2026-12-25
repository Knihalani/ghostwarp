// How fast lifted launches are. Not part of the suite; run with
//   tools/cpu-lock exclusive build/release/tests/test_lift_speed --gtest_also_run_disabled_tests
#include <dlfcn.h>
#include <gtest/gtest.h>

#include <chrono>

#include "corpus.h"
#include "ghostwarp/prim.h"
#include "lift/lift.h"

namespace {

using gwt::Argument;

template <class F> double best_ms(F&& f, double budget_ms = 700) {
  double best = 1e300, total = 0;
  for (int i = 0; i < 100 && (i < 3 || total < budget_ms); i++) {
    const auto start = std::chrono::steady_clock::now();
    f();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    best = std::min(best, ms);
    total += ms;
  }
  return best;
}
struct Lifted {
  double lift_ms, run_ms;
  std::string what;
};
Lifted measure(const char* file, const char* kernel, std::initializer_list<uint32_t> shape, std::vector<Argument> arguments, uint32_t contract = 0) {
  static std::map<std::string, std::unique_ptr<gwt::Corpus>> corpora;
  auto& corpus = corpora[file];
  if (!corpus) corpus = std::make_unique<gwt::Corpus>(file);
  gwt::Case c;
  c.text = c.kernel = kernel;
  std::copy(shape.begin(), shape.begin() + 3, c.grid);
  std::copy(shape.begin() + 3, shape.end(), c.block);
  c.arguments = std::move(arguments);
  gwt::World world(c, 1, gwt::World::Padded, false);
  const gw::KernelInfo info = corpus->info(c);
  std::optional<gw::lift::LiftPlan> plan;
  const double lift_ms = best_ms([&] {
    auto p = gw::lift::lift(*corpus->function(kernel), info, world.launch, {}, contract);
    if (p) plan = std::move(*p);
    else ADD_FAILURE() << kernel << ": " << p.error().detail;
  }, 100);
  if (!plan) return {lift_ms, 0, "refused"};
  uint64_t slots[32];
  gw::load_slots(info, world.launch.params, {}, slots);
  return {lift_ms, best_ms([&] { EXPECT_EQ(plan->run(slots), gw::rt::kNoFault); }), plan->kind + ": " + plan->detail};
}

using Sgemm = void (*)(int, int, int, int, int, int, float, const float*, int, const float*, int, float, float*, int);

TEST(Speed, DISABLED_MatrixProduct) {
  void* const blas = dlopen("libopenblas.so.0", RTLD_NOW | RTLD_LOCAL);
  const auto sgemm = blas ? reinterpret_cast<Sgemm>(dlsym(blas, "cblas_sgemm")) : nullptr;
  for (const int n : {256, 1024, 2048}) {
    const double cells = double(n) * n;
    const Lifted r = measure("pos", "mm_ijk", {uint32_t(n) / 16, uint32_t(n) / 16, 1, 16, 16, 1}, {{'f', cells}, {'f', cells}, {'f', cells}, {'I', double(n)}});
    double reference = 0;
    if (sgemm) {
      std::vector<float> a(size_t(cells), 0.5f), b(size_t(cells), 0.25f), c(static_cast<size_t>(cells));
      reference = best_ms([&] { sgemm(101, 111, 111, n, n, n, 1, a.data(), n, b.data(), n, 0, c.data(), n); });
    }
    const double giga = 2e-6 * n * cells;
    std::printf("product %4d: %8.2f ms = %6.1f GFLOP/s; OpenBLAS %8.2f ms = %6.1f GFLOP/s; lifting took %.2f ms; %s\n", n, r.run_ms, giga / r.run_ms, reference,
                reference > 0 ? giga / reference : 0, r.lift_ms, r.what.c_str());
  }
}
TEST(Speed, DISABLED_Fourier) {
  for (const int n : {4096, 50000, 65536}) {
    const Lifted r = measure("pos", "dft_mod", {uint32_t(n + 255) / 256, 1, 1, 256, 1, 1}, {{'f', 2.0 * n}, {'f', 2.0 * n}, {'U', double(n)}}, GW_CONTRACT_SPECTRAL);
    std::printf("fourier %6d: %8.3f ms; lifting took %.2f ms; %s\n", n, r.run_ms, r.lift_ms, r.what.c_str());
  }
}

}  // namespace
