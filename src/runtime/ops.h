// ops.h - how the operations that are not launches run. Module: runtime. For executors: the in-order one here and the planner.
#pragma once
#include "runtime/op.h"
#include "runtime/pool.h"

namespace gw::rt {

// Runs a Native, Copy, Copy2D, Set, Free or Unregister, and tells the ledger everything about it: materialises what the operation reads, notes what it writes,
// forgets what it frees. Event operations need no work, retiring them is enough. Not for launches and host functions. Leader only, outside regions.
// An error of a native operation comes back as fault_trap(code).
Fault run_plain_op(const Op& op);

// Operations that are retired without running once an error is sticky. The others still run: memory must be freed and host functions must be called.
constexpr bool dropped_after_error(OpKind k) {
  return k == OpKind::Launch || k == OpKind::LaunchLoop || k == OpKind::Native || k == OpKind::Copy || k == OpKind::Copy2D || k == OpKind::Set;
}

// The record that generated code sees, for a launch of `plan` with this grid. params: packed, 64-byte aligned, 64 readable bytes behind them.
LaunchOp make_launch(jit::LaunchPlan* plan, Dim3 grid, const void* params);

// The bytes between the first and the last one that a copy reads or writes.
inline Range copy_source(const Op& op) {
  const auto lo = uintptr_t(op.copy.src);
  return {lo, lo + (op.kind == OpKind::Copy2D ? op.copy.spitch * (op.copy.height - 1) : 0) + op.copy.bytes};
}
inline Range copy_destination(const Op& op) {
  const auto lo = uintptr_t(op.copy.dst);
  return {lo, lo + (op.kind == OpKind::Copy2D ? op.copy.dpitch * (op.copy.height - 1) : 0) + op.copy.bytes};
}

}  // namespace gw::rt
