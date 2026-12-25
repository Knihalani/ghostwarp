// bench.cpp - speed of the code that this module makes for well-known kernels, tile shape by tile shape. A tool, not a test:
//
//   vec_bench matmul 6x4x16x        rows x parts x lanes, axis; add w for whole block; or scalar; or auto for all proposals. Several can be given
//   vec_bench -t 4 -r 5 matmul 8x3x16x
//   vec_bench -ir matmul 6x4x16x    print the machine-independent code
//   vec_bench -passes nbody 1x2x16x where the compile time goes
//
// Run it as "tools/cpu-lock exclusive vec_bench ..." when the numbers decide something.
#include <immintrin.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassTimingInfo.h>
#include <llvm/Pass.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>

#include "problems.h"
#include "runtime/pool.h"
#include "support/backend_check.h"
#include "vec/compile.h"
#include "vec/vec.h"

using namespace gw;
using namespace gw::vec;

namespace {

jit::CompileSpec parse_shape(const std::string& s, const KernelInfo& info, const Problem& p) {
  jit::CompileSpec spec;
  spec.backend = jit::BackendId::Wfv;
  spec.isa = isa();
  int rows = 1, parts = 2, lanes = 16;
  char axis = 'x', whole = 0;
  if (s == "scalar") rows = parts = lanes = 1, spec.backend = jit::BackendId::Scalar;
  else if (std::sscanf(s.c_str(), "%dx%dx%d%c%c", &rows, &parts, &lanes, &axis, &whole) < 3) { std::fprintf(stderr, "bad shape %s\n", s.c_str()); std::exit(1); }
  const uint8_t a = uint8_t(axis - 'x');
  spec.tile = {uint8_t(lanes), uint8_t(parts), uint8_t(rows), a, uint8_t(a == 0 ? 1 : 0), whole == 'w'};
  if (!info.free_iteration_space()) spec.block = p.block;
  spec.contract = GW_CONTRACT_REASSOC;
  spec.effort = 2;
  if (info.gid_only) spec.loop_mode = kSplitRows;
  spec.entries = jit::kBlocks | (info.free_iteration_space() ? jit::kBox : 0);
  if (const char* s2 = std::getenv("GW_BENCH_STRIP")) spec.strip = uint16_t(std::atoi(s2));
  return spec;
}

std::vector<jit::Proposal> proposals(const std::string& text, const KernelInfo& info, const GwLaunch& launch) {
  llvm::LLVMContext ctx;
  const auto module = gwt::parse_ir(text, ctx);
  const analysis::KernelSummary summary = analysis::summarise(*module->getFunction("k"), info);
  return make_wfv_backend()->propose(info, summary, launch, {}, jit::kBlocks | (info.free_iteration_space() ? jit::kBox : 0), GW_CONTRACT_REASSOC);
}

// OS threads that wait actively for the next piece of work: launches take less time than starting threads.
class Crew {
 public:
  explicit Crew(int n) : n_(n) {
    for (int t = 1; t < n; t++) {
      threads_.emplace_back([this, t] {
        for (int round = 1;; round++) {
          while (round_.load() < round) _mm_pause();
          if (!work_) return;
          work_(t);
          done_++;
        }
      });
    }
  }
  ~Crew() { work_ = nullptr; round_++; for (auto& t : threads_) t.join(); }
  void run(std::function<void(int)> work) {
    work_ = std::move(work), done_ = 0;
    round_++;
    work_(0);
    while (done_.load() < n_ - 1) _mm_pause();
  }

 private:
  const int n_;
  std::vector<std::thread> threads_;
  std::function<void(int)> work_;
  std::atomic<int> round_{0}, done_{0};
};

// The boxes that an executor would cut the launch into: as the code asks, or a few rows of blocks each.
std::vector<GwBox> boxes(const Problem& p, const jit::CodeTraits& traits, int threads) {
  const uint32_t extent[3] = {p.grid.x * p.block.x, p.grid.y * p.block.y, p.grid.z * p.block.z};
  uint32_t step[3];
  for (int a = 0; a < 3; a++) step[a] = traits.chunk[a] ? traits.chunk[a] : extent[a];
  const int split = extent[1] > 1 ? 1 : 0;
  if (threads > 1) step[split] = std::min(step[split], std::max(1u, (extent[split] / uint32_t(threads * 6) + 47) / 48 * 48));
  std::vector<GwBox> list;
  for (uint32_t z = 0; z < extent[2]; z += step[2]) {
    for (uint32_t y = 0; y < extent[1]; y += step[1]) {
      for (uint32_t x = 0; x < extent[0]; x += step[0]) {
        list.push_back({{x, y, z}, {std::min(x + step[0], extent[0]), std::min(y + step[1], extent[1]), std::min(z + step[2], extent[2])}});
      }
    }
  }
  return list;
}

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace

int main(int argc, char** argv) {
  int threads = 1, repeat = 5, size = 0;
  bool print = false, passes = false;
  std::vector<std::string> words;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "-t") threads = std::atoi(argv[++i]);
    else if (a == "-r") repeat = std::atoi(argv[++i]);
    else if (a == "-n") size = std::atoi(argv[++i]);
    else if (a == "-ir") print = true;
    else if (a == "-passes") passes = true;
    else words.push_back(a);
  }
  if (words.empty()) { std::fprintf(stderr, "usage: vec_bench [-t threads] [-r repeat] [-n size] [-ir] kernel shape...\n"); return 1; }
  const Problem p = problem(words[0], size);
  const KernelInfo info = info_of(p);
  const std::string text = kernel_text(words[0]);
  if (words.size() == 1) words.push_back("1x2x16x");

  const ProblemLaunch bound(p);
  const GwLaunch& l = bound.launch;

  // "auto" stands for what the back end proposes.
  std::vector<std::pair<std::string, jit::CompileSpec>> todo;
  for (size_t w = 1; w < words.size(); w++) {
    if (words[w] != "auto") { todo.emplace_back(words[w], parse_shape(words[w], info, p)); continue; }
    for (const jit::Proposal& q : proposals(text, info, l)) {
      const jit::Tile& t = q.spec.tile;
      char name[64];
      std::snprintf(name, sizeof name, "%dx%dx%d%c%s e%d s%d", t.rows, t.parts, t.lanes, "xyz"[t.axis], t.whole_block ? "w" : "", q.spec.effort, q.spec.strip);
      todo.emplace_back(name, q.spec);
    }
  }

  for (const auto& [shape, spec] : todo) {
    const auto backend = spec.backend == jit::BackendId::Scalar ? vec::make_scalar_backend() : vec::make_wfv_backend();
    if (print || passes) {
      const double t0 = now();
      llvm::LLVMContext ctx;
      jit::BackendInput in;
      in.module = gwt::parse_ir(text, ctx);
      in.kernel = in.module->getFunction("k");
      in.ctx = &ctx;
      in.info = &info;
      const analysis::KernelSummary summary = analysis::summarise(*in.kernel, info);
      in.summary = &summary;
      auto tm = gwt::host_machine();
      in.tm = tm.get();
      in.symbol_prefix = "t_";
      auto e = backend->emit(std::move(in), spec);
      if (passes) {
        std::printf("%s: IR after %.1f ms, now the rest\n", shape.c_str(), (now() - t0) * 1e3);
        llvm::TimePassesIsEnabled = true;
        (void)compile_problem(*backend, text, info, spec);
        llvm::reportAndResetTimings();
      } else if (e.ok()) {
        e->module->print(llvm::outs(), nullptr);
      } else {
        std::printf("%s\n", e.error().detail.c_str());
      }
      continue;
    }
    const double t0 = now();
    auto c = compile_problem(*backend, text, info, spec);
    const double compile_ms = (now() - t0) * 1e3;
    if (!c.ok()) { std::printf("%-12s %-14s %s\n", words[0].c_str(), shape.c_str(), c.error().detail.c_str()); continue; }
    if (rt::reserve_worker_memory(p.shared, c->frame_bytes(l.threads_per_block, l.nblocks * l.threads_per_block), 0) != GW_OK) return 1;

    const std::vector<GwBox> list = c->box ? boxes(p, c->info.traits, threads) : std::vector<GwBox>();
    const uint64_t pieces = c->box ? list.size() : threads == 1 ? 1 : std::min<uint64_t>(l.nblocks, uint64_t(threads) * 8);
    std::atomic<uint64_t> next{0};
    auto work = [&](int worker) {
      for (uint64_t k; (k = next.fetch_add(1)) < pieces;) {
        if (c->box) c->box(&l, &rt::worker_ctx(worker), &list[k]);
        else c->blocks(&l, &rt::worker_ctx(worker), l.nblocks * k / pieces, l.nblocks * (k + 1) / pieces);
      }
    };
    double best = 1e30;
    Crew crew(threads);
    for (int r = 0; r < repeat; r++) {
      next = 0;
      const double start = now();
      crew.run(work);
      best = std::min(best, now() - start);
    }
    std::printf("%-12s %-14s %8.3f %-9s compile %6.1f ms  %s", words[0].c_str(), shape.c_str(), p.work / best * 1e-9, p.unit, compile_ms, c->info.traits.notes.c_str());
    if (!p.atomics) std::printf("  checksum %.10g", p.checksum());
    std::printf("\n");
    std::fflush(stdout);
  }
}
