// The executor that runs operations one after the other, exactly as submitted: the reference that every other executor must agree with.
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "runtime/device.h"
#include "runtime/ledger.h"
#include "runtime/ledger_internal.h"
#include "runtime/ops.h"
#include "runtime/pool_internal.h"
#include "runtime/profile.h"
#include "runtime/trace.h"

namespace gw::rt {
namespace {

// A launch cut into chunks of consecutive blocks.
struct LaunchCut {
  const GwLaunch* launch;
  const jit::Variant* variant;
  uint64_t blocks_per_chunk, blocks_per_call;
  static void run(void* self, uint32_t begin, uint32_t end, uint32_t slot) {
    const LaunchCut& c = *static_cast<LaunchCut*>(self);
    const uint64_t last = std::min(c.launch->nblocks, end * c.blocks_per_chunk);
    for (uint64_t b = begin * c.blocks_per_chunk; b < last; b += c.blocks_per_call) {
      c.variant->blocks(c.launch, &worker_ctx(slot), b, std::min(last, b + c.blocks_per_call));
    }
  }
};

Fault run_launch(const LaunchOp& op) {
  const GwLaunch& l = op.launch;
  const jit::Variant* v = op.plan->cls->best.load(std::memory_order_acquire);
  if (!v) {
    set_trap_text("the kernel has not been compiled, and the in-order executor cannot do it");
    return fault_trap(GW_ERROR_NOT_SUPPORTED);
  }
  if (Ledger::get().idle()) Ledger::get().note_unknown();
  else ledger_note_everything();     // footprints are the planner's business

  const uint64_t limit = v->traits.max_threads_per_call ? std::max<uint64_t>(1, v->traits.max_threads_per_call / l.threads_per_block) : l.nblocks;
  const bool ascending = op.plan->info->may_spin;
  uint64_t chunks = std::min<uint64_t>(l.nblocks, ascending ? 0xffff : 8 * num_slots());
  if (config().chunk) chunks = std::min<uint64_t>((l.nblocks + config().chunk - 1) / config().chunk, 0xffff);
  LaunchCut cut{&l, v, (l.nblocks + chunks - 1) / chunks, 0};
  chunks = (l.nblocks + cut.blocks_per_chunk - 1) / cut.blocks_per_chunk;
  cut.blocks_per_call = std::min(limit, cut.blocks_per_chunk);
  if (reserve_worker_memory(l.shared_bytes, v->traits.frame_bytes(l.threads_per_block, cut.blocks_per_call * l.threads_per_block), 0) != GW_OK) {
    set_trap_text("no memory for the private and shared memory of the kernel");
    return fault_trap(GW_ERROR_OUT_OF_MEMORY);
  }
  RegionOptions opt;
  opt.mxcsr = op.plan->mxcsr;
  opt.ascending = ascending;
  return parallel_for(uint32_t(chunks), 1, LaunchCut::run, &cut, opt);
}

void report(const Op& op, const LaunchOp& launch, uint64_t exec_ns) {
  gwLaunchReport r{};
  r.struct_size = sizeof r;
  r.slots = num_slots();
  r.lanes = 1;
  r.epoch = op.epoch;
  r.threads = launch.launch.nblocks * launch.launch.threads_per_block;
  r.exec_ns = exec_ns;
  std::snprintf(r.backend, sizeof r.backend, "in-order");
  report_launch(op.stream, r);
  profile_launch(launch.plan->info->name, exec_ns, r.threads, 0);
}

Fault run_loop(const LaunchLoop& loop) {
  alignas(64) uint64_t params[GW_FAST_WORDS + 8] = {};
  for (uint64_t rep = 0; rep < loop.reps; rep++) {
    for (uint64_t i = 0; i < loop.iters; i++) {
      for (uint32_t k = 0; k < loop.period; k++) {
        const LaunchLoop::Item& item = loop.body[k];
        for (uint32_t w = 0; w < item.nwords; w++) params[w] = item.first[w] + i * uint64_t(item.stride[w]);
        if (const Fault f = run_launch(make_launch(item.plan, item.plan->grid, params))) return f;
      }
    }
  }
  return kNoFault;
}

class InOrder final : public Executor {
 public:
  void drain(OpLog& log, uint64_t until, uint32_t) override {
    while (log.head() < until) {
      const uint64_t seq = log.head();
      const Op& op = log.at(seq);
      if (op.kind == OpKind::HostFn) {
        log.run_host_fn();
        continue;
      }
      log.retire_to(seq + 1, log.failed() && dropped_after_error(op.kind) ? kNoFault : run(op));
    }
  }
  Fault run_now(const LaunchOp& op, uint32_t, uint32_t) override { return run_launch(op); }
  Admission admit(const LaunchOp&) override { return {}; }

 private:
  static Fault run(const Op& op) {
    if (op.kind == OpKind::LaunchLoop) return run_loop(*op.loop);
    if (op.kind != OpKind::Launch) return run_plain_op(op);
    if (!reports_enabled() && !tracing()) return run_launch(op.launch);
    const uint64_t t0 = now_ns();
    const Fault f = run_launch(op.launch);
    const uint64_t t1 = now_ns();
    if (!f && reports_enabled()) report(op, op.launch, t1 - t0);
    trace_span("launch", permanent_name(op.launch.plan->info->name), t0, t1, current_slot(), op.epoch);
    return f;
  }
};

}  // namespace
std::unique_ptr<Executor> make_inorder_executor() { return std::make_unique<InOrder>(); }
}  // namespace gw::rt
