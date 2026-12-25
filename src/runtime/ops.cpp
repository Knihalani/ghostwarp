#include "runtime/ops.h"

#include "runtime/arena_internal.h"
#include "runtime/engine_code.h"
#include "runtime/ledger.h"
#include "runtime/memops.h"

namespace gw::rt {
namespace {

Range span_range(const gwSpan& s) { return {uintptr_t(s.p), uintptr_t(s.p) + s.bytes}; }

Fault run_native(const Op& op) {
  Ledger& ledger = Ledger::get();
  for (uint32_t i = 0; i < op.native.nspans; i++) if (op.native.spans[i].mode & GW_READ) ledger.materialise(span_range(op.native.spans[i]));
  // The function may write less than the span, so what a shadow holds there is still needed: covers = false.
  for (uint32_t i = 0; i < op.native.nspans; i++) if (op.native.spans[i].mode & GW_WRITE) ledger.note_write(span_range(op.native.spans[i]), false);
  const EngineCode scope;
  return fault_trap(op.native.fn(op.native.ctx));
}

}  // namespace

LaunchOp make_launch(jit::LaunchPlan* plan, Dim3 grid, const void* params) {
  LaunchOp op{plan, {}};
  GwLaunch& l = op.launch;
  l.params = params;
  for (int a = 0; a < 3; a++) {
    l.grid[a] = grid[a];
    l.block[a] = plan->block[a];
  }
  l.nblocks = grid.count();
  l.threads_per_block = uint32_t(plan->block.count());
  l.shared_bytes = plan->shared_bytes;
  l.dynamic_shared = (plan->info->static_shared + 15) / 16 * 16;
  l.plan = plan;
  return op;
}

Fault run_plain_op(const Op& op) {
  Ledger& ledger = Ledger::get();
  switch (op.kind) {
    case OpKind::Native: return run_native(op);
    case OpKind::Copy:
      ledger.materialise(copy_source(op));
      ledger.note_write(copy_destination(op), true);
      return copy_memory(op.copy.dst, op.copy.src, op.copy.bytes);
    case OpKind::Copy2D:
      ledger.materialise(copy_source(op));
      ledger.note_write(copy_destination(op), op.copy.dpitch == op.copy.bytes);
      return copy_memory_2d(op.copy.dst, op.copy.dpitch, op.copy.src, op.copy.spitch, op.copy.bytes, op.copy.height);
    case OpKind::Set: {
      const auto lo = uintptr_t(op.set.dst);
      ledger.note_write({lo, lo + op.set.count * op.set.value_bytes}, true);
      return set_memory(op.set.dst, op.set.value, op.set.value_bytes, op.set.count);
    }
    case OpKind::Free:
      ledger.note_free(arena_range(uintptr_t(op.free.p)));
      arena_free(op.free.p);
      return kNoFault;
    case OpKind::Unregister:
      return fault_trap(arena_unregister(op.free.p));  // GW_OK is no fault
    default: return kNoFault;
  }
}

}  // namespace gw::rt
