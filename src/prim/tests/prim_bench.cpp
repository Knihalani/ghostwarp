// prim_bench.cpp - prints the speed of the primitives. Not a test. Usage: prim_bench [name] [log2 of n]. Run it under "tools/cpu-lock exclusive".
#include <sys/mman.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "base/cpu.h"
#include "ghostwarp/prim.h"
#include "runtime/pool.h"

using namespace gw;
using namespace gw::prim;

namespace {

template <class T> std::unique_ptr<T[], decltype(&std::free)> allocate(size_t n) {
  constexpr size_t kHugePage = size_t(2) << 20;  // device memory uses them, too
  const size_t bytes = (n * sizeof(T) + kHugePage) / kHugePage * kHugePage;
  auto* p = static_cast<T*>(std::aligned_alloc(kHugePage, bytes));
  madvise(p, bytes, MADV_HUGEPAGE);
  std::memset(static_cast<void*>(p), 1, bytes);
  return {p, &std::free};
}

// Best of several runs; `prepare` is not timed.
double best_ns(const std::function<void()>& prepare, const std::function<gwResult()>& run) {
  double best = 1e30, total = 0;
  for (int i = 0; i < 30 && (i < 3 || total < 2.5e8); i++) {
    prepare();
    const uint64_t start = now_ns();
    if (run() != GW_OK) return -1;
    const double ns = double(now_ns() - start);
    best = std::min(best, ns);
    total += ns;
  }
  return best;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string only = argc > 1 ? argv[1] : "all";
  const std::vector<int> logs = argc > 2 ? std::vector<int>{std::atoi(argv[2])} : std::vector<int>{14, 18, 22, 24};
  printf("isa %s, %u slots\n%-16s %10s %12s %12s\n", isa_name(isa()), rt::num_slots(), "primitive", "n", "ns/element", "Melem/s");
  for (int log : logs) {
    const size_t n = size_t(1) << log;
    auto a = allocate<uint32_t>(n), b = allocate<uint32_t>(n), c = allocate<uint32_t>(n), d = allocate<uint32_t>(n), source = allocate<uint32_t>(n);
    auto flags = allocate<uint8_t>(n);
    std::mt19937 rng(1);
    for (size_t i = 0; i < n; i++) source[i] = rng(), flags[i] = source[i] & 1;
    std::vector<char> memory(std::max({scan_scratch<uint32_t>(n), sort_scratch(n, 4, 4), select_scratch(n), topk_scratch(n, 100), histogram_scratch(256)}));
    const Ctx ctx{memory.data(), memory.size(), 0};
    auto* f = reinterpret_cast<float*>(a.get());
    auto* g = reinterpret_cast<float*>(b.get());
    size_t kept;
    uint32_t u, index[100], histogram[256];
    float x, values[100];
    auto nothing = [] {};
    auto ones = [&] { for (size_t i = 0; i < n; i++) f[i] = 1.0f + float(source[i] & 1023); };
    auto keys = [&] { std::memcpy(a.get(), source.get(), n * 4); };
    auto show = [&](const char* name, const std::function<void()>& prepare, const std::function<gwResult()>& run) {
      if (only != "all" && only != name) return;
      const double ns = best_ns(prepare, run);
      printf("%-16s %10zu %12.4f %12.1f\n", name, n, ns / double(n), double(n) / ns * 1e3);
      fflush(stdout);
    };
    keys();
    show("reduce_u32", nothing, [&] { return reduce(ctx, a.get(), n, Op::Add, 0u, &u); });
    show("scan_u32", nothing, [&] { return scan(ctx, a.get(), b.get(), n, Op::Add, 0u, false); });
    show("compress", nothing, [&] { return compress(ctx, a.get(), flags.get(), b.get(), n, &kept); });
    show("partition", nothing, [&] { return partition(ctx, a.get(), flags.get(), b.get(), n, &kept); });
    show("histogram_u8", nothing, [&] { return histogram_u8(ctx, reinterpret_cast<uint8_t*>(a.get()), n, histogram); });
    show("sort_keys", keys, [&] { return sort_keys(ctx, a.get(), b.get(), n, 0, 32, false); });
    show("sort_pairs", keys, [&] { return sort_pairs(ctx, a.get(), c.get(), b.get(), d.get(), n, 0, 32, false); });
    show("rng_bits", nothing, [&] { return rng_bits(ctx, Philox{1, 2}, 0, a.get(), n); });
    show("rng_uniform", nothing, [&] { return rng_uniform(ctx, Philox{1, 2}, 0, f, n); });
    show("rng_normal", nothing, [&] { return rng_normal(ctx, Philox{1, 2}, 0, f, n); });
    ones();
    show("reduce_f32", nothing, [&] { return reduce(ctx, f, n, Op::Add, 0.0f, &x); });
    show("scan_f32", nothing, [&] { return scan(ctx, f, g, n, Op::Add, 0.0f, false); });
    show("histogram_even", nothing, [&] { return histogram_even(ctx, f, n, 0.0f, 1024.0f, 256, histogram); });
    show("topk_100", nothing, [&] { return topk(ctx, f, n, 100, values, index); });
    const size_t side = size_t(1) << (log / 2);
    show("transpose", nothing, [&] { return transpose(ctx, f, side, g, n / side, n / side, side); });
    for (int64_t length : {int64_t(64), int64_t(1024), int64_t(8192), int64_t(n / 2)}) {  // complex numbers
      if (length > int64_t(n / 2)) continue;
      const std::string name = "fft_" + (length == int64_t(n / 2) ? "one" : std::to_string(length));
      if (only != "all" && only != name) continue;
      FftPlan* p;
      if (fft_plan(&p, 1, &length, FftType::C2C, 1, length, 1, length, int64_t(n / 2) / length) != GW_OK) continue;
      std::vector<char> work(fft_scratch(p));
      const double ns = best_ns(nothing, [&] { return fft_exec(Ctx{work.data(), work.size(), 0}, p, f, g, false); });
      printf("%-16s %10zu %12.4f %12.1f GFLOP/s\n", name.c_str(), n / 2, ns / double(n / 2), 5 * std::log2(double(length)) * double(n / 2) / ns);
      fft_destroy(p);
    }
  }
}
