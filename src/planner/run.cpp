// run.cpp - the plain path: one launch as submitted, cut into chunks, split over the slots.
#include <time.h>
#include <xmmintrin.h>

#include <algorithm>
#include <mutex>
#include <numeric>
#include <unordered_set>

#include "base/cpu.h"
#include "base/env.h"
#include "planner/plain.h"
#include "runtime/pool.h"

namespace gw::planner {
namespace {

constexpr double kChunkNs = 5000;            // long enough to hide a steal, short enough to balance
constexpr uint32_t kMaxChunks = 65535;       // limit of parallel_for
constexpr uint32_t kChunksPerSlot = 256;     // more chunks than this balance nothing and cost claims
constexpr uint32_t kGuessChunksPerSlot = 32; // the length of a chunk is unknown: cut finer
constexpr uint32_t kCacheLine = 64;
constexpr uint64_t kReportNs = 2000;         // shorter launches are not timed: that would take a good part of their time
constexpr uint64_t kReportChunkNs = 200;     // shorter chunks tell the tuner more about the clock than about the code
constexpr uint64_t kReportEvery = 16;        // a settled class is still measured now and then, because data and machine change

uint64_t thread_cpu_ns() {
  timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return uint64_t(t.tv_sec) * 1'000'000'000u + uint64_t(t.tv_nsec);
}

// The write with the most bytes per thread whose address depends on the global id: its cache lines should not be shared by two chunks.
const analysis::ConcreteAccess* widest_output(const analysis::ConcreteFootprint* fp) {
  if (!fp || !fp->known) return nullptr;
  const analysis::ConcreteAccess* best = nullptr;
  for (const analysis::ConcreteAccess& a : fp->accesses) {
    if (a.mode != analysis::Mode::Write || !a.gid_affine) continue;
    if (!best || a.extra_hi - a.extra_lo > best->extra_hi - best->extra_lo) best = &a;
  }
  return best;
}

// Threads along an axis that write the same cache line of the output. 0 if that is no whole number, or if every thread has its own line.
uint32_t threads_per_line(const analysis::ConcreteAccess& out, int axis) {
  const uint64_t stride = uint64_t(std::abs(out.tid_stride[axis]));
  return stride == 0 || stride >= kCacheLine || kCacheLine % stride ? 0 : uint32_t(kCacheLine / stride);
}

// Rounds the step of an axis so that chunk edges fall on cache line boundaries of the output.
void align_axis(Cut& cut, int axis, const analysis::ConcreteAccess& out) {
  const uint32_t line = threads_per_line(out, axis);
  if (line == 0 || cut.step[axis] >= cut.extent[axis]) return;
  cut.step[axis] = (cut.step[axis] + line - 1) / line * line;
  if (out.tid_stride[axis] < 0) return;
  const uint64_t stride = kCacheLine / line, first = out.base + uint64_t(out.extra_lo);  // address written by the thread at coordinate 0 of this axis
  if (first % stride == 0) cut.shift[axis] = uint32_t(first % kCacheLine / stride);
}

void finish_boxes(Cut& cut) {
  uint64_t n = 1;
  for (int a = 0; a < 3; a++) {
    cut.count[a] = uint32_t((uint64_t(cut.extent[a]) + cut.shift[a] + cut.step[a] - 1) / cut.step[a]);
    n *= cut.count[a];
  }
  cut.chunks = uint32_t(std::min<uint64_t>(n, UINT32_MAX));
  cut.threads_per_chunk = uint64_t(cut.step[0]) * cut.step[1] * cut.step[2];
}

// Boxes of the shape that the code asks for. An axis it does not care about is split only if there would be too few chunks for the slots otherwise.
Cut cut_boxes(const rt::LaunchOp& op, const jit::CodeTraits& traits, const analysis::ConcreteFootprint* fp, uint32_t slots) {
  Cut cut;
  cut.boxes = true;
  for (int a = 0; a < 3; a++) {
    cut.extent[a] = op.launch.grid[a] * op.launch.block[a];
    cut.step[a] = traits.chunk[a] ? std::min(traits.chunk[a], cut.extent[a]) : cut.extent[a];
  }
  const analysis::ConcreteAccess* out = widest_output(fp);
  auto align = [&] {
    std::fill(cut.shift, cut.shift + 3, 0u);
    if (out) for (int a = 0; a < 3; a++) align_axis(cut, a, *out);
    finish_boxes(cut);
  };
  align();
  for (int a = 2; a >= 0 && cut.chunks < 4 * slots && slots > 1; a--) {
    if (traits.chunk[a] || cut.extent[a] < 2) continue;
    const uint32_t want = (4 * slots + cut.chunks - 1) / cut.chunks;
    cut.step[a] = std::max(1u, cut.extent[a] / want);
    align();
  }
  if (const uint64_t limit = traits.max_threads_per_call) {
    // Rows of the outer axes first: they are the cheapest to cut. Never above the limit: chunks of less than a cache line cannot be aligned.
    for (int a = 2; a >= 0 && cut.threads_per_chunk > limit; a--) {
      const uint64_t others = cut.threads_per_chunk / cut.step[a];
      cut.step[a] = uint32_t(std::max<uint64_t>(1, limit / others));
      cut.shift[a] = 0;
      const uint32_t line = out ? threads_per_line(*out, a) : 0;
      if (line && cut.step[a] >= line) {
        cut.step[a] -= cut.step[a] % line;
        align_axis(cut, a, *out);
      }
      finish_boxes(cut);
    }
  }
  while (cut.chunks > kMaxChunks) {  // widen the axis with the most chunks
    const int a = int(std::max_element(cut.count, cut.count + 3) - cut.count);
    cut.step[a] *= 2;
    finish_boxes(cut);
  }
  return cut;
}

Cut cut_blocks(const rt::LaunchOp& op, jit::Estimate est, uint32_t slots) {
  const uint64_t blocks = op.launch.nblocks;
  Cut cut;
  uint64_t chunks;
  if (op.plan->info->may_spin) {
    chunks = blocks;                 // a chunk may wait for the blocks before it: nothing may run behind a waiting block on the same slot
  } else if (config().chunk) {
    chunks = (blocks + config().chunk - 1) / config().chunk;
  } else if (est.trusted) {
    chunks = uint64_t(std::clamp(est.ns / kChunkNs, 1.0, double(kChunksPerSlot) * slots));
    chunks = std::max<uint64_t>(chunks, slots);
  } else {
    chunks = uint64_t(kGuessChunksPerSlot) * slots;
  }
  chunks = std::clamp<uint64_t>(chunks, 1, std::min<uint64_t>(blocks, kMaxChunks));
  cut.blocks_per_chunk = (blocks + chunks - 1) / chunks;
  cut.chunks = uint32_t((blocks + cut.blocks_per_chunk - 1) / cut.blocks_per_chunk);
  cut.threads_per_chunk = cut.blocks_per_chunk * op.launch.threads_per_block;
  return cut;
}

// Everything a chunk needs. One launch runs at a time (rt::Lead), so one static record serves; a record on the leader's stack made every region
// 46-94 ns slower, because its cache lines are never the same (design note runtime.md, 1.2).
struct alignas(128) Region {
  const GwLaunch* launch;
  jit::LaunchPlan* plan;
  jit::Tuner* tuner;
  jit::Choice choice;
  Cut cut;
  bool timed;                        // report chunks to the tuner
};
Region g_region;

void run_chunk(const Region& r, const jit::Variant* v, WorkerCtx* ctx, uint32_t chunk) {
  const GwLaunch& launch = *r.launch;
  if (r.cut.boxes) {
    const GwBox box = r.cut.box(chunk);
    v->box(&launch, ctx, &box);
    return;
  }
  const uint64_t begin = chunk * r.cut.blocks_per_chunk;
  run_blocks(*v, launch, ctx, begin, std::min(launch.nblocks, begin + r.cut.blocks_per_chunk));
}

uint64_t threads_of(const Region& r, uint32_t chunk) {
  if (r.cut.boxes) {
    const GwBox b = r.cut.box(chunk);
    return uint64_t(b.hi[0] - b.lo[0]) * (b.hi[1] - b.lo[1]) * (b.hi[2] - b.lo[2]);
  }
  const uint64_t begin = chunk * r.cut.blocks_per_chunk;
  return (std::min(r.launch->nblocks, begin + r.cut.blocks_per_chunk) - begin) * r.launch->threads_per_block;
}

// Region function. Holds nothing that a longjmp out of guest code could leak.
void run_chunks(void*, uint32_t begin, uint32_t end, uint32_t slot) {
  const Region& r = g_region;
  WorkerCtx* ctx = &rt::worker_ctx(slot);
  for (uint32_t c = begin; c < end; c++) {
    const jit::Variant* v = r.tuner->pick(r.choice, *r.plan, slot);
    if (!r.timed) {
      run_chunk(r, v, ctx, c);
      continue;
    }
    const uint64_t cpu0 = thread_cpu_ns(), t0 = now_ns();
    run_chunk(r, v, ctx, c);
    const uint64_t wall = now_ns() - t0, cpu = thread_cpu_ns() - cpu0;
    // More wall time than CPU time: somebody else had the core. Such a chunk says nothing about the code.
    if (wall >= kReportChunkNs && wall <= cpu + cpu / 16) r.tuner->report(*r.plan, v, threads_of(r, c), wall);
  }
  if (r.launch->flags & GW_LAUNCH_NT_STORES) _mm_sfence();
}

// Denormals: a launch that is mysteriously slow. Tell the user once per kernel, with the factor if it is known.
void note_denormals(const rt::LaunchOp& op, jit::Estimate est, uint64_t ns, uint32_t slots) {
  op.plan->cls->denormal_launches.fetch_add(1, std::memory_order_relaxed);
  if (!log_enabled(1)) return;
  static std::mutex mu;
  static std::unordered_set<uint64_t>* warned = new std::unordered_set<uint64_t>;
  {
    std::lock_guard g(mu);
    if (!warned->insert(hash_bytes(op.plan->info->name.data(), op.plan->info->name.size())).second) return;
  }
  char factor[64] = "";
  const double slowdown = est.trusted && est.ns > 0 ? double(ns) * slots / est.ns : 0;
  // The time of a tiny launch is mostly the overhead of launching, so the factor would say nothing about denormals.
  if (slowdown > 1.2 && est.ns > 1e5) std::snprintf(factor, sizeof factor, " (this launch took %.1fx its usual time)", slowdown);
  log(1, "kernel %s computes with fp32 denormals, which are slow on this CPU%s; GW_CONTRACT=ftz treats them as zero", op.plan->info->name.c_str(), factor);
}

rt::Fault failed(const rt::LaunchOp& op, const Error& e) {
  set_error(e);
  log(1, "launch of %s failed: %s", op.plan->info->name.c_str(), e.detail.c_str());
  return rt::fault_trap(e.code == GW_OK ? GW_ERROR_UNKNOWN : e.code);
}

}  // namespace

GwBox Cut::box(uint32_t chunk) const {
  const uint32_t index[3] = {chunk % count[0], chunk / count[0] % count[1], chunk / count[0] / count[1]};
  GwBox b;
  for (int a = 0; a < 3; a++) {
    const uint64_t lo = uint64_t(index[a]) * step[a], hi = lo + step[a];
    b.lo[a] = uint32_t(lo > shift[a] ? lo - shift[a] : 0);
    b.hi[a] = uint32_t(std::min<uint64_t>(extent[a], hi - shift[a]));
  }
  return b;
}

void run_blocks(const jit::Variant& v, const GwLaunch& launch, WorkerCtx* ctx, uint64_t begin, uint64_t end) {
  const uint64_t limit = v.traits.max_threads_per_call;
  if (limit == 0 || (end - begin) * launch.threads_per_block <= limit) {
    v.blocks(&launch, ctx, begin, end);
    return;
  }
  const uint64_t step = std::max<uint64_t>(1, limit / launch.threads_per_block);
  for (uint64_t b = begin; b < end; b += step) v.blocks(&launch, ctx, b, std::min(end, b + step));
}

void run_box(const jit::Variant& v, const GwLaunch& launch, WorkerCtx* ctx, const GwBox& box) {
  const uint64_t limit = v.traits.max_threads_per_call;
  const uint64_t n[3] = {box.hi[0] - box.lo[0], box.hi[1] - box.lo[1], box.hi[2] - box.lo[2]};
  if (limit == 0 || n[0] * n[1] * n[2] <= limit) {
    v.box(&launch, ctx, &box);
    return;
  }
  const int axis = n[2] > 1 ? 2 : n[1] > 1 ? 1 : 0;  // halves of the outermost axis
  if (n[axis] < 2) return v.box(&launch, ctx, &box);
  GwBox lower = box, upper = box;
  lower.hi[axis] = upper.lo[axis] = box.lo[axis] + uint32_t(n[axis] / 2);
  run_box(v, launch, ctx, lower);
  run_box(v, launch, ctx, upper);
}

Cut cut_launch(const rt::LaunchOp& op, const jit::CodeTraits& traits, bool has_box, const analysis::ConcreteFootprint* fp, jit::Estimate est, uint32_t slots) {
  const bool wants_box = traits.chunk[0] || traits.chunk[1] || traits.chunk[2];
  if (wants_box && has_box && !config().chunk && !op.plan->info->may_spin) return cut_boxes(op, traits, fp, slots);
  return cut_blocks(op, est, slots);
}

rt::Fault run_choice(const rt::LaunchOp& op, const jit::Choice& choice, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info) {
  jit::LaunchPlan& plan = *op.plan;
  const jit::Variant& first = *choice.v[0];
  const bool spins = plan.info->may_spin;
  const jit::Estimate est = jit::estimate(plan, op.launch);
  const uint32_t slots = rt::num_slots();
  const bool inline_run = slots == 1 || (est.trusted && est.ns < rt::parallel_threshold_ns());

  Region& r = g_region;
  r.launch = &op.launch;
  r.plan = &plan;
  r.tuner = &env.tuner;
  r.choice = choice;
  r.cut = cut_launch(op, first.traits, first.box != nullptr, fp, est, inline_run ? 1 : slots);
  if (r.cut.boxes) {  // every variant must be able to run the same chunks
    r.choice.n = uint32_t(std::remove_if(r.choice.v, r.choice.v + r.choice.n, [](const jit::Variant* v) { return !v->box; }) - r.choice.v);
  }
  const uint64_t count = plan.cls->launches.fetch_add(1, std::memory_order_relaxed);
  r.timed = (count % kReportEvery == 0 || plan.cls->tuning.load(std::memory_order_relaxed) < 2) && !(est.trusted && est.ns < double(kReportNs));

  const size_t frame = r.choice.frame_bytes(op.launch.threads_per_block, r.cut.threads_per_chunk);
  if (gwResult e = rt::reserve_worker_memory(op.launch.shared_bytes, frame, 0); e != GW_OK) {
    return failed(op, {e, "no memory for the workers' shared memory and frames"});
  }

  uint32_t fp_flags = 0;
  rt::RegionOptions opt;
  opt.mxcsr = plan.mxcsr;
  opt.ascending = spins;
  opt.fp_flags = &fp_flags;
  const uint64_t t0 = now_ns();
  const rt::Fault fault = inline_run ? rt::run_inline(r.cut.chunks, run_chunks, nullptr, opt) : rt::parallel_for(r.cut.chunks, 1, run_chunks, nullptr, opt);
  const uint64_t ns = now_ns() - t0;

  constexpr uint32_t kDenormalSeen = 1u << 1 | 1u << 4;  // denormal operand, underflow
  constexpr uint32_t kFlushToZero = 1u << 15;
  const bool denormals = (fp_flags & kDenormalSeen) && !(plan.mxcsr & kFlushToZero);
  if (denormals) note_denormals(op, est, ns, inline_run ? 1 : slots);
  if (info) {
    info->backend = jit::backend_name(first.spec.backend);
    info->lanes = first.spec.tile.lanes * first.spec.tile.parts;
    info->slots = inline_run ? 1 : std::min(slots, r.cut.chunks);
    info->used_contract = first.traits.used_contract | (plan.info->contracted ? uint32_t(GW_CONTRACT_FMA) : 0);
    for (uint32_t i = 1; i < r.choice.n; i++) info->used_contract |= r.choice.v[i]->traits.used_contract;
    info->denormals = denormals;
    info->ns = ns;
  }
  return fault;
}

rt::Fault run_launch(const rt::LaunchOp& op, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info) {
  if (op.launch.nblocks == 0 || op.launch.threads_per_block == 0) return rt::kNoFault;
  auto choice = env.tuner.choose(*op.plan, op.launch, fp);
  if (!choice.ok()) return failed(op, choice.error());
  return run_choice(op, *choice, fp, env, info);
}

rt::Fault run_launch(const rt::LaunchOp& op, const analysis::ConcreteFootprint* fp, ExecEnv& env) { return run_launch(op, fp, env, nullptr); }

}  // namespace gw::planner
