// bench.cpp - what the engine costs per launch and per compile. Not a test: run it alone on a quiet machine, under tools/cpu-lock exclusive.
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <vector>

#include "base/cpu.h"
#include "base/env.h"
#include "fakes.h"
#include "jit/engine/impl.h"
#include "support/samples.h"

using namespace gw;

namespace {

// Median over 21 batches of the time of one call.
template <class F> double ns_per_call(uint32_t calls, F f) {
  std::vector<double> t;
  for (int batch = 0; batch < 21; batch++) {
    const uint64_t start = now_ns();
    for (uint32_t i = 0; i < calls; i++) f(i);
    t.push_back(double(now_ns() - start) / calls);
  }
  std::sort(t.begin(), t.end());
  return t[t.size() / 2];
}
void show(const char* what, double value, const char* unit) { std::printf("%-58s %10.1f %s\n", what, value, unit); }

}  // namespace

int main() {
  auto& backends = jit::engine().backends;
  for (auto& b : backends) b.store(nullptr);
  jit::Engine::get().register_backend(std::make_unique<gwt::LoopBackend>(jit::BackendId::Wfv));

  auto program = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).load();
  const uint64_t t0 = now_ns();
  jit::Kernel& k = **program->kernel("saxpy");
  const uint64_t t1 = now_ns();
  gwt::Saxpy s(64, 32);
  jit::LaunchPlan& p = **k.plan({64, 1, 1}, {32, 1, 1}, 0, 0);
  const bool ok = k.ensure(p, s.launch).ok();
  const uint64_t t2 = now_ns();
  if (!ok) return 1;
  show("first kernel: canonicalise, summarise (starts LLVM)", double(t1 - t0) * 1e-3, "us");
  show("first variant: emit, compile, link", double(t2 - t1) * 1e-3, "us");

  std::vector<double> lower;
  for (int i = 0; i < 9; i++) {
    auto again = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).load();
    const uint64_t start = now_ns();
    if (!again->kernel("saxpy").ok()) return 1;
    lower.push_back(double(now_ns() - start) * 1e-3);
  }
  std::sort(lower.begin(), lower.end());
  show("later kernel: canonicalise, summarise", lower[lower.size() / 2], "us");
  for (uint8_t effort = 0; effort <= 3; effort++) {
    std::vector<double> t;
    for (uint8_t i = 0; i < 9; i++) {
      jit::CompileSpec spec;
      spec.backend = jit::BackendId::Wfv;
      spec.effort = effort;
      spec.tile.rows = uint8_t(10 + i);  // another key, the same code
      const uint64_t start = now_ns();
      if (!k.variant(spec).ok()) return 1;
      t.push_back(double(now_ns() - start) * 1e-3);
    }
    std::sort(t.begin(), t.end());
    char what[64];
    std::snprintf(what, sizeof what, "one variant of saxpy, effort %d", effort);
    show(what, t[t.size() / 2], "us");
  }

  {
    // A later process finds the code on disk. Two programs with the same kernel stand for the two processes: they share nothing but the cache.
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("gw_jit_bench_" + std::to_string(getpid()));
    jit::engine().disk = jit::DiskCache(directory.string());
    std::vector<double> t;
    for (int i = 0; i < 9; i++) {
      jit::CompileSpec spec;
      spec.backend = jit::BackendId::Wfv;
      spec.strip = uint16_t(100 + i);
      auto writer = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).load(), reader = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).load();
      if (!(*writer->kernel("saxpy"))->variant(spec).ok()) return 1;
      jit::Kernel& later = **reader->kernel("saxpy");
      const uint64_t start = now_ns();
      if (!later.variant(spec).ok()) return 1;
      t.push_back(double(now_ns() - start) * 1e-3);
    }
    std::sort(t.begin(), t.end());
    show("one variant from the disk cache: read, check, link", t[t.size() / 2], "us");
    std::printf("%-58s %10llu\n", "disk hits", static_cast<unsigned long long>(jit::Engine::get().counters().disk_hits));
    jit::engine().disk = jit::DiskCache("off");
    std::filesystem::remove_all(directory);
  }

  uint64_t sink = 0;
  show("plan(), known shape", ns_per_call(100000, [&](uint32_t) { sink += uint64_t((*k.plan({64, 1, 1}, {32, 1, 1}, 0, 0))->block.x); }), "ns");
  show("plan(), one of 32 known shapes in turn", ns_per_call(100000, [&](uint32_t i) { sink += uint64_t((*k.plan({64 + i % 32, 1, 1}, {32, 1, 1}, 0, 0))->grid.x); }), "ns");
  uint32_t fresh = 100000;
  show("plan(), new grid of a known class", ns_per_call(100, [&](uint32_t) { sink += uint64_t((*k.plan({fresh++, 1, 1}, {32, 1, 1}, 0, 0))->grid.x); }), "ns");

  config_for_tests().tune = true;
  auto launch = [&] {
    auto c = jit::Tuner::get().choose(p, s.launch, nullptr);
    sink += (*c).v[0]->id;
    jit::Tuner::get().report(p, c->v[0], 2048, 50000);
  };
  show("choose() and report(), first launches of a class", ns_per_call(3, [&](uint32_t) { launch(); }), "ns");
  for (int i = 0; i < 2000; i++) launch();
  jit::Engine::get().wait_idle();
  for (int i = 0; i < 2000; i++) launch();
  std::printf("%-58s %10d\n", "state after 4000 launches (2 = settled)", int(p.cls->tuning.load()));
  show("choose(), settled", ns_per_call(100000, [&](uint32_t) { sink += (*jit::Tuner::get().choose(p, s.launch, nullptr)).n; }), "ns");
  show("choose() and report(), settled", ns_per_call(100000, [&](uint32_t) { launch(); }), "ns");
  std::printf("%llu\n", static_cast<unsigned long long>(sink));
  return 0;
}
