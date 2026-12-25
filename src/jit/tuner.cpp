// Stub: always the best known variant, never a special one, learns nothing. Prototype: scratchpad moonshot-launch-100ns/src/tuner.cpp.
#include "jit/engine.h"

namespace gw::jit {

Tuner& Tuner::get() { static Tuner t; return t; }

Expected<Choice> Tuner::choose(LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint*, uint32_t entries) {
  const Variant* v = p.cls->best.load(std::memory_order_acquire);
  if (!v || (v->entries() & entries) != entries) {
    auto compiled = p.kernel->ensure(p, launch, entries);
    if (!compiled.ok()) return compiled.error();
    v = *compiled;
  }
  Choice c;
  c.v[0] = v;
  c.n = 1;
  return c;
}
const Variant* Tuner::pick_racing(const Choice& c, LaunchPlan&, uint32_t) { return c.v[0]; }
void Tuner::report(LaunchPlan&, const Variant*, uint64_t, uint64_t) {}
void Tuner::flush() {}

}  // namespace gw::jit
