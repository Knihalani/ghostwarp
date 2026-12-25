#include "planner/loop_facts.h"

#include <algorithm>

#include "planner/window.h"
#include "runtime/arena.h"

namespace gw::planner {
namespace {

using analysis::ConcreteAccess;
using analysis::Mode;

struct Moving {                      // an access and its step per iteration
  ConcreteAccess access;
  int64_t step;
};

Range shifted(Range r, int64_t by) { return {uintptr_t(int64_t(r.lo) + by), uintptr_t(int64_t(r.hi) + by)}; }

// Everything the access touches in any iteration.
Range span_of(const Moving& m, uint64_t iters) {
  const Range last = shifted(m.access.hull, m.step * int64_t(iters - 1));
  return {std::min(m.access.hull.lo, last.lo), std::max(m.access.hull.hi, last.hi)};
}

bool must_keep_order(const ConcreteAccess& a, const ConcreteAccess& b) {
  if (a.mode == Mode::Read && b.mode == Mode::Read) return false;
  return !(a.mode == Mode::Atomic && b.mode == Mode::Atomic && a.commutes && b.commutes && a.op == b.op);
}

// Adds what follows from access a in some iteration i and access b in iteration i + n, for all n.
void relate(const Moving& a, const Moving& b, uint64_t iters, LoopFacts* facts) {
  if (!span_of(a, iters).overlaps(span_of(b, iters))) return;
  auto give_up = [&] {
    facts->iterations_independent &= iters == 1;
    facts->threads.status = DistanceBox::Unknown;
  };
  if (a.step != b.step) return give_up();
  if (a.step == 0) {                 // the same for every n
    const DistanceBox d = distance_between(a.access, b.access);
    if (d.status != DistanceBox::None) facts->iterations_independent &= iters == 1;
    facts->threads.include(d);
    return;
  }
  // The hulls meet for those n with  a.lo - b.hi < n * step < a.hi - b.lo.
  constexpr int64_t kMaxTried = 64;
  const int64_t step = std::abs(a.step), sign = a.step < 0 ? -1 : 1, most = int64_t(iters - 1);
  int64_t above = int64_t(a.access.hull.lo) - int64_t(b.access.hull.hi), below = int64_t(a.access.hull.hi) - int64_t(b.access.hull.lo);
  if (sign < 0) {
    const int64_t t = above;
    above = -below;
    below = -t;
  }
  const int64_t from = std::max(-most, above / step - 1), to = std::min(most, below / step + 1);
  if (to - from > kMaxTried) return give_up();
  for (int64_t n = from; n <= to; n++) {
    ConcreteAccess later = b.access;
    later.base += uintptr_t(n * b.step);
    later.hull = shifted(later.hull, n * b.step);
    const DistanceBox d = distance_between(a.access, later);
    if (n != 0 && d.status != DistanceBox::None) facts->iterations_independent = false;
    facts->threads.include(d);
  }
}

}  // namespace

LoopFacts facts_about(const rt::LaunchLoop& loop) {
  LoopFacts facts;
  if (!loop.iters || !loop.reps) return facts;
  std::vector<std::vector<Moving>> accesses(loop.period);
  for (uint32_t k = 0; k < loop.period; k++) {
    LoopFacts::Item item;
    for (uint32_t w = 0; w < loop.body[k].nwords; w++) item.params_move |= loop.iters > 1 && loop.body[k].stride[w] != 0;
    const BodyMotion motion = motion_of(loop, k);
    if (!motion.only_bases_move) return facts;
    LoopLaunch l;
    l.set(loop, 0, k);
    footprint_of_plan(l.op, motion.slots.data(), &item.fp);
    if (!item.fp.known || !item.fp.order_free) return facts;
    for (const ConcreteAccess& a : item.fp.accesses) {
      Moving m{a, a.slot >= 0 ? motion.step[size_t(a.slot)] : 0};
      if (m.step != 0) {
        // Hulls are clipped to the allocation where the access is now. Somewhere else the clip would be a different one.
        const Range allocation = rt::arena_range(a.hull.lo);
        if (a.affine && a.gid_affine) {
          m.access.hull = touched_by(a, a.guard);
        } else if (allocation.size()) {
          m.access.hull = allocation;
          m.step = 0;
        } else {
          return facts;
        }
      }
      item.step.push_back(m.step);
      accesses[k].push_back(m);
    }
    facts.body.push_back(std::move(item));
  }
  facts.known = facts.iterations_independent = true;
  for (uint32_t k = 0; k < loop.period; k++) {
    for (uint32_t l = 0; l < loop.period; l++) {
      for (const Moving& a : accesses[k]) for (const Moving& b : accesses[l]) if (must_keep_order(a.access, b.access)) relate(a, b, loop.iters, &facts);
    }
  }
  return facts;
}

}  // namespace gw::planner
