#include "planner/exec.h"

#include <algorithm>
#include <cstring>
#include <queue>

#include "base/cpu.h"
#include "base/env.h"
#include "planner/bulk.h"
#include "planner/knowledge.h"
#include "runtime/arena.h"
#include "runtime/trace.h"

namespace gw::planner {
namespace {

using rt::OpKind;
using Id = PendingGraph::Id;
using State = PendingGraph::State;

rt::Counter g_launches("launches");
rt::Counter g_fused("launches.fused");       // launches that an action ran instead of the plain path
rt::Counter g_elided("launches.elided");     // launches that were never run
rt::Counter g_groups("planner.groups");
rt::Counter g_threads_skipped("threads.skipped");

// The launches of a loop one after the other. Constants are read by the code itself, so each launch sees what the one before it wrote.
rt::Fault run_loop(const rt::LaunchLoop& loop, ExecEnv& env, RunInfo* info) {
  LoopLaunch l;
  for (uint64_t r = 0; r < loop.reps; r++) {
    for (uint64_t i = 0; i < loop.iters; i++) {
      for (uint32_t k = 0; k < loop.period; k++) {
        l.set(loop, i, k);
        if (const rt::Fault f = run_launch(l.op, nullptr, env, info)) return f;
      }
    }
  }
  return rt::kNoFault;
}

uint64_t threads_in(const rt::Op& op) {
  if (op.kind == OpKind::Launch) return op.launch.launch.nblocks * op.launch.launch.threads_per_block;
  if (op.kind != OpKind::LaunchLoop) return 0;
  uint64_t n = 0;
  for (uint32_t k = 0; k < op.loop->period; k++) n += op.loop->body[k].plan->grid.count() * op.loop->body[k].plan->block.count();
  return n * op.loop->iters * op.loop->reps;
}

uint64_t launches_in(const rt::Op& op) {
  if (op.kind == OpKind::Launch) return 1;
  return op.kind == OpKind::LaunchLoop ? op.loop->period * op.loop->iters * op.loop->reps : 0;
}

}  // namespace

rt::Fault run_op(const rt::Op& op, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info) {
  switch (op.kind) {
    case OpKind::Launch: return run_launch(op.launch, fp, env, info);
    case OpKind::LaunchLoop: return run_loop(*op.loop, env, info);
    case OpKind::Native: {
      const gwResult r = op.native.fn(op.native.ctx);
      return r == GW_OK ? rt::kNoFault : rt::fault_trap(r);
    }
    case OpKind::Copy: return bulk_copy(op.copy.dst, op.copy.src, op.copy.bytes);
    case OpKind::Copy2D: return bulk_copy2d(op.copy.dst, op.copy.dpitch, op.copy.src, op.copy.spitch, op.copy.bytes, op.copy.height);
    case OpKind::Set: return bulk_set(op.set.dst, op.set.value, op.set.value_bytes, op.set.count);
    case OpKind::Free: {
      const Range r = rt::arena_range(uintptr_t(op.free.p));
      if (r.size()) env.ledger.note_free(r);
      return rt::arena_free(op.free.p) ? rt::kNoFault : rt::fault_trap(GW_ERROR_INVALID_VALUE);
    }
    case OpKind::Unregister: {
      const Range r = rt::arena_range(uintptr_t(op.free.p));
      if (r.size()) env.ledger.note_free(r);
      return rt::fault_trap(rt::arena_unregister(op.free.p));  // GW_OK is no fault
    }
    case OpKind::EventRecord:
    case OpKind::EventWait: return rt::kNoFault;
    case OpKind::HostFn: break;
  }
  GW_CHECK_INTERNAL(!"a host function reached the planner");
  return rt::kNoFault;
}

void announce(rt::Ledger& ledger, const analysis::ConcreteFootprint& fp) {
  if (ledger.idle()) {
    ledger.note_unknown();
    return;
  }
  if (!fp.known) {
    ledger.materialise(kAllMemory);
    ledger.note_write(kAllMemory, false);
    return;
  }
  for (const Range& r : fp.reads) ledger.materialise(r);
  for (const Range& r : fp.writes) ledger.note_write(r, false);
}

void GraphRunner::report(Id i, const RunInfo& info, uint32_t passes, uint64_t threads_skipped) {
  const rt::Op& op = *g.nodes[i].op;
  gwLaunchReport r = {};
  r.struct_size = sizeof r;
  r.used_contract = info.used_contract;
  r.passes = passes;
  r.lanes = info.lanes;
  r.slots = info.slots;
  r.flags = info.denormals ? uint32_t(GW_REPORT_DENORMALS) : 0;
  r.epoch = op.epoch;
  r.threads = threads_in(op);
  r.threads_skipped = threads_skipped;
  r.exec_ns = info.ns;
  std::strncpy(r.backend, info.backend, sizeof r.backend - 1);
  rt::report_launch(op.stream, r);
}

rt::Fault GraphRunner::run_plain(Id i) {
  const PendingGraph::Node& n = g.nodes[i];
  const rt::Op& op = *n.op;
  if (op.kind != OpKind::Free && op.kind != OpKind::Unregister && op.kind != OpKind::EventRecord && op.kind != OpKind::EventWait) announce(env.ledger, *n.fp);
  RunInfo info;
  const uint64_t t0 = now_ns();
  const rt::Fault f = run_op(op, n.fp, env, &info);
  const uint64_t ns = now_ns() - t0, launches = launches_in(op);
  if (!launches || f) return f;
  g_launches.add(launches);
  if (op.kind == OpKind::Launch) Knowledge::get().record_plain(*op.launch.plan, ns);
  if (rt::reports_enabled()) {
    info.ns = ns;
    report(i, info, 0, 0);
  }
  if (rt::tracing()) rt::trace_span("launch", "plain", t0, t0 + ns, env.slot, threads_in(op));
  return rt::kNoFault;
}

rt::Fault GraphRunner::run_group(uint32_t index) {
  PendingGraph::Impl::Group& group = *g.groups[index];
  const uint64_t signature = g.signature(group.nodes, nullptr);
  if (env.ledger.idle()) env.ledger.note_unknown();
  else for (Id i : group.nodes) if (g.nodes[i].op->kind != OpKind::Free) announce(env.ledger, *g.nodes[i].fp);

  const uint64_t t0 = now_ns();
  const rt::Fault f = check_is_due() ? run_checked(g, group, env) : group.action->run(env);
  const uint64_t ns = now_ns() - t0;
  if (f) return f;
  g_groups.add();
  uint64_t threads = 0, launches = 0;
  for (Id i : group.nodes) {
    const rt::Op& op = *g.nodes[i].op;
    threads += threads_in(op);
    launches += launches_in(op);
    if (op.kind != OpKind::Free) continue;
    if (const rt::Fault failed = run_op(op, nullptr, env, nullptr)) return failed;
  }
  g_launches.add(launches);
  g_fused.add(launches);
  g_threads_skipped.add(group.info.threads_skipped);
  Knowledge::get().record_run(signature, ns);
  if (!config().check) feedback(group.info, ns);  // a checked run took twice as long and more
  if (rt::reports_enabled()) {
    RunInfo info;
    info.backend = group.info.backend;
    info.used_contract = group.info.used_contract;
    info.slots = rt::num_slots();
    for (Id i : group.nodes) {
      const uint64_t mine = threads_in(*g.nodes[i].op);
      if (!mine) continue;
      const double share = threads ? double(mine) / double(threads) : 0;
      info.ns = uint64_t(double(ns) * share);
      report(i, info, pass_bit(group.info.pass), uint64_t(double(group.info.threads_skipped) * share));
    }
  }
  if (rt::tracing()) rt::trace_span("group", group.info.pass, t0, t0 + ns, env.slot, launches);
  return rt::kNoFault;
}

// A node that belongs to no group.
rt::Fault GraphRunner::run_single(Id i) {
  const rt::Op& op = *g.nodes[i].op;
  if (g.nodes[i].state != State::Dead) {
    if (op.kind == OpKind::LaunchLoop && g.items[i]->expansion != PendingGraph::Impl::kNone) return rest(op);
    return run_plain(i);
  }
  const uint64_t launches = launches_in(op);
  if (!launches) return rt::kNoFault;
  g_launches.add(launches);
  g_elided.add(launches);
  g_threads_skipped.add(threads_in(op));
  if (rt::reports_enabled()) {
    RunInfo info;
    info.backend = "none";
    report(i, info, pass_bit(g.items[i]->killed_by), threads_in(op));
  }
  return rt::kNoFault;
}

rt::Fault GraphRunner::run() {
  const uint32_t n = uint32_t(g.nodes.size());
  constexpr uint32_t kNone = PendingGraph::Impl::kNone;
  if (g.groups.empty()) {            // also the case of a graph that was never linked
    for (Id i = 0; i < n; i++) {
      if (const rt::Fault f = run_single(i)) return f;
      done(i);
    }
    return rt::kNoFault;
  }

  // Units are groups and single nodes, named by their first node. A unit is ready when nothing outside it has to run first.
  std::vector<Id> unit(n);
  for (Id i = 0; i < n; i++) unit[i] = g.items[i]->group == kNone ? i : g.groups[g.items[i]->group]->nodes.front();
  std::vector<uint32_t> waiting(n, 0);
  for (Id i = 0; i < n; i++) for (uint32_t e = g.pred_begin[i]; e < g.pred_begin[i + 1]; e++) waiting[unit[i]] += unit[g.pred_list[e]] != unit[i];
  std::priority_queue<Id, std::vector<Id>, std::greater<>> ready;
  for (Id i = 0; i < n; i++) if (unit[i] == i && !waiting[i]) ready.push(i);

  uint32_t finished = 0;
  auto release = [&](Id i) {
    for (uint32_t e = g.succ_begin[i]; e < g.succ_begin[i + 1]; e++) {
      const Id s = g.succ_list[e];
      if (unit[s] != unit[i] && --waiting[unit[s]] == 0) ready.push(unit[s]);
    }
    finished++;
    done(i);
  };
  while (!ready.empty()) {
    const Id u = ready.top();
    ready.pop();
    if (g.items[u]->group == kNone) {
      if (const rt::Fault f = run_single(u)) return f;
      release(u);
      continue;
    }
    const uint32_t group = g.items[u]->group;
    if (const rt::Fault f = run_group(group)) return f;
    for (Id i : g.groups[group]->nodes) release(i);
  }
  GW_CHECK_INTERNAL(finished == n);    // replace() keeps the graph of groups acyclic
  return rt::kNoFault;
}

}  // namespace gw::planner
