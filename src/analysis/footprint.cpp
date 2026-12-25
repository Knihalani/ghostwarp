// Conservative stub: nothing is known about any launch. Prototypes: scratchpad moonshot-launch-100ns/src/expr.cpp, moonshot-time-tiling/src/launch_tiler.h.
#include "analysis/footprint.h"

#include <limits>

namespace gw::analysis {

struct FootprintPlan {};

SymbolValues symbols_for(const KernelInfo& k, const GwLaunch&, std::span<const Range>) {
  SymbolValues s;
  s.nslots = int(k.slots.size());
  s.v.assign(size_t(s.nslots) + kLaunchSymbols, 0);
  return s;
}
Interval range_of(const Expr&, const SymbolValues&, uint32_t) { return {}; }
bool has_unknown(const Expr& e) {
  if (e.kind == Expr::Unknown) return true;
  for (const Expr& x : e.s) if (has_unknown(x)) return true;
  return false;
}

std::shared_ptr<const FootprintPlan> bind(const Footprint&, const Expr&, const KernelInfo&, Dim3, Dim3, uint32_t) { return std::make_shared<FootprintPlan>(); }
void concretise(const FootprintPlan&, const LaunchValues&, FindAllocation, ConcreteFootprint* out) { *out = {}; }
int write_hulls(const FootprintPlan&, const LaunchValues&, FindAllocation, Range*, uint32_t) { return -1; }
double launch_cost(const FootprintPlan&, const LaunchValues&) { return std::numeric_limits<double>::quiet_NaN(); }

void concretise_once(const Footprint& f, const KernelInfo& k, const GwLaunch& launch, std::span<const Range> globals, FindAllocation find, ConcreteFootprint* out) {
  const Dim3 grid(launch.grid[0], launch.grid[1], launch.grid[2]), block(launch.block[0], launch.block[1], launch.block[2]);
  std::vector<uint64_t> slots(k.slots.size());
  load_slots(k, launch.params, globals, slots.data());
  concretise(*bind(f, {}, k, grid, block, launch.dynamic_shared), {slots.data(), globals, grid}, find, out);
}

bool ConcreteAccess::same_as(const ConcreteAccess&) const { return false; }
bool conflict(const ConcreteFootprint&, const ConcreteFootprint&) { return true; }
void encode(const Footprint&, std::vector<int64_t>*) {}
bool decode(const int64_t**, const int64_t*, Footprint*) { return false; }
void encode(const Expr&, std::vector<int64_t>*) {}
bool decode(const int64_t**, const int64_t*, Expr*) { return false; }

}  // namespace gw::analysis
