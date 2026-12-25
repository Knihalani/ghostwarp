#include "run_kernel.h"

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <csetjmp>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>

#include "base/cpu.h"
#include "runtime/pool.h"
#include "support/backend_check.h"
#include "support/reference.h"
#include "vec/compile.h"
#include "vec/vec.h"

namespace gw::vec {

std::string Outputs::difference(const Outputs& o) const {
  auto compare = [](const char* name, const auto& got, const auto& want) -> std::string {
    int wrong = 0;
    size_t first = 0;
    for (size_t i = 0; i < want.size(); i++) if (got[i] != want[i] && !wrong++) first = i;
    if (!wrong) return "";
    return std::string(name) + "[" + std::to_string(first) + "] is " + std::to_string(got[first]) + " instead of " + std::to_string(want[first]) + ", " +
           std::to_string(wrong) + " wrong; ";
  };
  return compare("out", out, o.out) + compare("fout", fout, o.fout) + compare("cnt", cnt, o.cnt);
}

Fenced::Fenced(size_t bytes) : bytes_((bytes + 63) & ~size_t(63)) {
  constexpr size_t kPage = 4096;
  mapped_ = ((bytes_ + kPage - 1) & ~(kPage - 1)) + 2 * kPage;
  map_ = static_cast<char*>(mmap(nullptr, mapped_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (map_ == MAP_FAILED || mprotect(map_, kPage, PROT_NONE) || mprotect(map_ + mapped_ - kPage, kPage, PROT_NONE)) std::abort();
  begin_ = map_ + mapped_ - kPage - bytes_;
}
Fenced::~Fenced() { munmap(map_, mapped_); }

KernelRun::KernelRun(const RandomKernel& kernel, Dim3 grid, Dim3 block, uint64_t seed)
    : kernel_(kernel), threads_(size_t(grid.x) * grid.y * grid.z * block.x * block.y * block.z), in_(4 * kInputs), fin_(4 * kInputs),
      out_(4 * kOutputsPerThread * threads_), fout_(4 * kOutputsPerThread * threads_), cnt_(4 * kCounters), shared_(kernel.info.static_shared) {
  std::mt19937 rng(static_cast<uint32_t>(seed * 7919 + 1));
  for (int32_t& v : in_.as<int32_t>()) v = int32_t(rng()) >> (rng() % 28);
  for (float& v : fin_.as<float>()) v = float(int32_t(rng()) >> 20) * 0.03125f;
  launch_.grid[0] = grid.x, launch_.grid[1] = grid.y, launch_.grid[2] = grid.z;
  launch_.block[0] = block.x, launch_.block[1] = block.y, launch_.block[2] = block.z;
  launch_.nblocks = uint64_t(grid.x) * grid.y * grid.z;
  launch_.threads_per_block = block.x * block.y * block.z;
  launch_.shared_bytes = launch_.dynamic_shared = kernel.info.static_shared;
  auto at = [](const Fenced& f) { return static_cast<void*>(f.as<char>().data()); };
  params_ = {at(in_), at(fin_), at(out_), at(fout_), at(cnt_), int32_t(rng() % 100), int32_t(rng() % 9), float(rng() % 64) * 0.25f - 4, {}};
  launch_.params = &params_;
}

std::vector<jit::Guard> KernelRun::guards() const {
  using G = jit::Guard;
  std::vector<G> list;
  for (uint16_t a = 0; a < 5; a++) for (uint16_t b = a + 1; b < 5; b++) list.push_back({G::NoAlias, a, b});
  list.push_back({G::SlotEquals, 5, 0, uint32_t(params_.n)});
  list.push_back({G::SlotInRange, 6, 0, 0, 8});
  for (uint16_t axis = 0; axis < 3; axis++) list.push_back({G::GridAtMost, axis, 0, uint64_t(launch_.grid[axis]) * launch_.block[axis] + axis});
  return list;
}

void KernelRun::reset() {
  std::ranges::fill(out_.as<int32_t>(), -1);
  std::ranges::fill(fout_.as<float>(), -1.0f);
  std::ranges::fill(cnt_.as<int32_t>(), 0);
}
Outputs KernelRun::collect() const {
  auto copy = [](std::span<int32_t> s) { return std::vector<int32_t>(s.begin(), s.end()); };
  Outputs o{copy(out_.as<int32_t>()), copy(cnt_.as<int32_t>()), {}};
  for (float f : fout_.as<float>()) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    o.fout.push_back(std::isnan(f) ? 0x7FC00000u : bits);
  }
  return o;
}

namespace {

// Like the runtime: a trap ends the launch by leaving the generated code with longjmp.
std::jmp_buf landing;
uint64_t trapped = 0;
[[noreturn]] void trap(const GwLaunch*, WorkerCtx*, uint32_t code, uint64_t thread) { trapped = thread; std::longjmp(landing, int(code)); }
const gwt::Symbol kRuntime[] = {{"gw_rt_trap", reinterpret_cast<const void*>(&trap)}, {"gw_rt_spin", reinterpret_cast<const void*>(&gw_rt_spin)}};

}  // namespace

// GW_FUZZ_TIME=1 shows where the time of the tests goes. CPU time, because tools/cpu-lock stops tests while a benchmark is running.
class Clock {
 public:
  explicit Clock(const char* what) : what_(what), begin_(now()) {}
  ~Clock() { if (std::getenv("GW_FUZZ_TIME")) std::fprintf(stderr, "%s %.1f ms\n", what_, (now() - begin_) * 1e3); }

 private:
  static double now() {
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
  }
  const char* what_;
  double begin_;
};

uint64_t trapped_thread() { return trapped; }

Outputs KernelRun::reference() {
  reset();
  const Clock clock("reference");
  gwt::run_reference(kernel_.ir, kernel_.info, launch_);
  return collect();
}

Outputs KernelRun::run(const jit::Backend& backend, const jit::CompileSpec& spec, Through how, std::string* error) {
  reset();
  auto c = [&] {
    const Clock clock("compile");
    return gwt::compile(backend, kernel_.ir, kernel_.info, spec, kRuntime);
  }();
  if (!c.ok()) { *error = c.error().detail; return {}; }
  // Nothing may depend on what is in the memory of the worker, and nothing outside may be touched.
  const uint64_t threads = threads_;
  const size_t frame_bytes = c->frame_bytes(launch_.threads_per_block, threads);
  const Fenced frame(frame_bytes);
  std::ranges::fill(frame.as<char>(), char(0xA5));
  std::ranges::fill(shared_.as<char>(), char(0x5A));
  WorkerCtx worker;
  worker.frame = frame.as<char>().data(), worker.frame_cap = frame_bytes;
  worker.shared = shared_.as<char>().data(), worker.shared_cap = shared_.as<char>().size();
  if (const int code = setjmp(landing)) { *error = "trap " + std::to_string(code); return {}; }
  switch (how) {
    case Through::Blocks: c->blocks(&launch_, &worker, 0, launch_.nblocks); break;
    case Through::BlocksInPieces: {
      uint64_t at = 0;
      for (uint64_t step = 1; at < launch_.nblocks; at += step, step = step % 4 + 1) c->blocks(&launch_, &worker, at, std::min(at + step, launch_.nblocks));
      break;
    }
    case Through::Box: {
      if (!c->box) { *error = "no box entry"; return {}; }
      // Bounds that have nothing to do with tiles or blocks.
      const uint32_t end[3] = {launch_.grid[0] * launch_.block[0], launch_.grid[1] * launch_.block[1], launch_.grid[2] * launch_.block[2]};
      const uint32_t cut[2] = {end[0] / 3, end[1] - end[1] / 4};
      for (int part = 0; part < 4; part++) {
        const bool right = part & 1, low = part & 2;
        const GwBox box = {{right ? cut[0] : 0, low ? cut[1] : 0, 0}, {right ? end[0] : cut[0], low ? end[1] : cut[1], end[2]}};
        c->box(&launch_, &worker, &box);
      }
      break;
    }
    case Through::Log: {
      if (c->info.log_blocks.empty()) { *error = "no log entry"; return {}; }
      auto log_blocks = reinterpret_cast<GwBlocksFn>(c->jit->lookup(c->info.log_blocks.c_str()));
      std::vector<StoreLog::Rec> records(threads * 64);
      StoreLog log;
      log.rec = records.data(), log.cap = records.size(), log.n = 0;
      worker.log = &log;
      log_blocks(&launch_, &worker, 0, launch_.nblocks);
      worker.log = nullptr;
      const Outputs untouched = collect();
      for (int32_t v : untouched.out) if (v != -1) { *error = "logging has written to memory"; return {}; }
      if (log.n > log.cap) { *error = "log too long"; return {}; }
      for (size_t i = 0; i < log.n; i++) std::memcpy(reinterpret_cast<void*>(records[i].addr), records[i].bytes, records[i].size);
      break;
    }
    case Through::Threads: {
      if (!c->threads) { *error = "no threads entry"; return {}; }
      std::vector<uint64_t> list(threads);
      for (uint64_t i = 0; i < threads; i++) list[i] = i;
      std::shuffle(list.begin(), list.end(), std::mt19937(5));
      const uint64_t half = threads / 2 + 3 < threads ? threads / 2 + 3 : threads;
      c->threads(&launch_, &worker, list.data(), half);
      c->threads(&launch_, &worker, list.data() + half, threads - half);
      break;
    }
  }
  return collect();
}

std::vector<jit::CompileSpec> all_specs(const RandomKernel& kernel, Dim3 block) {
  std::vector<jit::CompileSpec> specs;
  auto add = [&](int lanes, int parts, int rows, int axis, int row_axis, bool whole, Isa isa, uint8_t effort) {
    jit::CompileSpec s;
    s.backend = jit::BackendId::Wfv;
    s.isa = isa;
    s.tile = {uint8_t(lanes), uint8_t(parts), uint8_t(rows), uint8_t(axis), uint8_t(row_axis), whole};
    if (!kernel.info.free_iteration_space()) s.block = block;
    s.entries = jit::kBlocks | (kernel.info.free_iteration_space() ? jit::kBox | jit::kThreads : 0);
    s.effort = effort;
    specs.push_back(s);
  };
  const bool wide = isa() >= Isa::Avx512Base;
  const Isa best = isa();
  if (wide) add(16, 2, 1, 0, 1, false, best, 2);
  add(8, 1, 1, 0, 1, false, Isa::Avx2, 1);
  if (kernel.info.uses_warp_ops) {
    add(8, 4, 1, 0, 1, false, best, 2);
    return specs;
  }
  add(4, 2, 3, 0, 1, false, best, 2);
  if (kernel.info.gid_only) specs.back().strip = 3;
  if (wide) add(16, 1, 2, 1, 0, false, best, 0);
  add(wide ? 64 : 32, 1, 1, 0, 1, false, best, 1);
  const uint32_t threads = block.x * block.y * block.z;
  if (!kernel.info.free_iteration_space() && threads <= 1024) {
    const int parts = block.x <= 8 ? 1 : block.x <= 16 ? 2 : block.x <= 32 ? 4 : 8;
    if (threads / block.x <= 64) add(8, parts, 1, 0, 1, true, best, 2);
  }
  return specs;
}

void expect_same_everywhere(const RandomKernel& k, Dim3 grid, Dim3 block, uint64_t seed, bool with_reference, size_t few) {
  const auto wfv = make_wfv_backend(), scalar = make_scalar_backend();
  KernelRun runner(k, grid, block, seed);
  Outputs want;
  auto check = [&](const jit::Backend& backend, const jit::CompileSpec& spec, Through how, const std::string& what) {
    std::string error;
    const Outputs got = runner.run(backend, spec, how, &error);
    EXPECT_EQ(error, "") << what;
    if (error.empty() && !want.out.empty()) EXPECT_EQ(got.difference(want), "") << what;
    return got;
  };
  if (with_reference) want = runner.reference();
  const bool free = k.info.free_iteration_space();
  jit::CompileSpec one;
  one.backend = jit::BackendId::Scalar;
  one.isa = isa();
  one.tile = {1, 1, 1, 0, 1, false};
  one.entries = free ? jit::kBlocks | jit::kBox | jit::kThreads : jit::kBlocks;
  if (!free) one.block = block;
  const Outputs by_scalar = check(*scalar, one, Through::Blocks, "scalar");
  if (!with_reference) want = by_scalar;
  std::vector<jit::CompileSpec> specs = all_specs(k, block);
  std::rotate(specs.begin(), specs.begin() + std::ptrdiff_t(seed % specs.size()), specs.end());
  if (specs.size() > few) specs.resize(few);
  uint64_t n = seed / specs.size() + seed;  // every spec meets every entry in time
  for (jit::CompileSpec& spec : specs) {
    // Which blocks get a branch around them when nobody is there must not matter.
    static constexpr const char* kGuardCosts[] = {"24", "0", "1000000"};
    setenv("GW_VEC_GUARD_COST", kGuardCosts[n % 3], 1);
    Through how = Through::Blocks;
    if (free) how = std::array{Through::Blocks, k.info.gid_only ? Through::Box : Through::Blocks, Through::BlocksInPieces, Through::Threads}[n % 4];
    if (k.info.gid_only && n % 3) spec.loop_mode = kSplitRows;
    if (n % 5 < 2) spec.guards = runner.guards();
    spec.fp16 = spec.isa >= Isa::Avx512 && n % 2 && use_fp16();
    spec.entries = how == Through::Box ? jit::kBox : how == Through::Threads ? jit::kThreads : jit::kBlocks;
    check(*wfv, spec, how, describe(spec) + " guard cost " + std::getenv("GW_VEC_GUARD_COST") + " through " + std::to_string(int(how)) + (spec.guards.empty() ? "" : " with guards"));
    n++;
  }
  if (!k.info.uses_atomics && with_reference && (few > specs.size() || seed % 3 == 0)) {
    for (const jit::Backend* backend : {wfv.get(), scalar.get()}) {
      jit::CompileSpec spec = one;
      if (backend == wfv.get()) spec = all_specs(k, block)[0];
      spec.entries = jit::kBlocks | jit::kLogBlocks;
      spec.guards = runner.guards();  // without them the inputs could be the outputs, and then there is no log entry
      check(*backend, spec, Through::Log, describe(spec) + " log");
    }
  }
  unsetenv("GW_VEC_GUARD_COST");
}

std::string describe(const jit::CompileSpec& s) {
  const jit::Tile& t = s.tile;
  return "tile " + std::to_string(t.rows) + "x" + std::to_string(t.parts) + "x" + std::to_string(t.lanes) + " axis " + "xyz"[t.axis] + (t.whole_block ? " whole block" : "") +
         " isa " + std::to_string(int(s.isa)) + " effort " + std::to_string(s.effort);
}

}  // namespace gw::vec
