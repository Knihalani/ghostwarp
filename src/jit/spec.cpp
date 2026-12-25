// CompileSpec::key is complete; admissible() lacks the footprint guards and estimate() is a stub.
#include "analysis/footprint.h"
#include "jit/plan.h"

namespace gw::jit {

const char* backend_name(BackendId b) {
  constexpr const char* n[] = {"interp", "scalar", "tier0", "wfv", "reform"};
  return n[uint8_t(b)];
}

uint64_t CompileSpec::key() const {
  uint64_t h = GW_CODE_ABI;
  auto add = [&](auto... v) { ((h = hash_combine(h, uint64_t(v))), ...); };
  add(backend, isa, fp16, bf16, entries, contract);
  add(tile.lanes, tile.parts, tile.rows, tile.axis, tile.row_axis, tile.whole_block);
  add(block.x, block.y, block.z, grid.x, grid.y, grid.z);
  add(inline_budget, nt, prefetch_bytes, strip, loop_mode, effort, guards.size());
  for (const Guard& g : guards) add(g.kind, g.a, g.b, g.value, g.value2);
  return h;
}

bool admissible(const Variant& v, const LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint* fp) {
  for (int a = 0; a < 3; a++) {
    if (v.spec.block[a] && v.spec.block[a] != launch.block[a]) return false;
    if (v.spec.grid[a] && v.spec.grid[a] != launch.grid[a]) return false;
  }
  for (const Guard& g : v.traits.guards) {
    const Slot* s = g.a < p.info->slots.size() ? &p.info->slots[g.a] : nullptr;
    const bool on_slot = g.kind <= Guard::SlotAligned;
    if (on_slot && !s) return false;
    const uint64_t x = on_slot ? load_slot(*s, launch.params, p.globals) : 0;
    switch (g.kind) {
      case Guard::SlotEquals: if (x != g.value) return false; break;
      case Guard::SlotInRange: if (sign_extend(x, s->size) < int64_t(g.value) || sign_extend(x, s->size) > int64_t(g.value2)) return false; break;
      case Guard::SlotAligned: if (x % g.value) return false; break;
      case Guard::NoAlias: return false;  // stub: needs the hulls in fp
      case Guard::OrderFree: if (!fp || !fp->order_free) return false; break;
      case Guard::GridAtMost: if (uint64_t(launch.grid[g.a]) * launch.block[g.a] > g.value) return false; break;
    }
  }
  return true;
}

Estimate estimate(const LaunchPlan&, const GwLaunch&) { return {0, false}; }

}  // namespace gw::jit
