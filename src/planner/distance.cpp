#include "planner/distance.h"

#include <algorithm>
#include <cstdlib>

namespace gw::planner {
namespace {

using analysis::ConcreteAccess;
using analysis::Mode;

int64_t floor_div(int64_t x, int64_t y) { return x / y - (x % y < 0); }  // y > 0

// Two accesses with the same strides overlap for the distance d iff  -bytes_a < gap - sum stride[k] * d[k] < bytes_b,  gap = start_a - start_b. The axes are
// visited in order of decreasing stride; on each, every value that the remaining axes could still make up for is tried. So wrap-around into the next row is
// found like everything else, and nothing is assumed about the relation of the strides.
struct Search {
  int64_t stride[3];                 // >= 0
  int64_t min[3], max[3];            // possible distances per axis, from the guards
  int64_t bytes_a, bytes_b;
  int order[3] = {0, 1, 2};
  int64_t d[3] = {0, 0, 0};
  int budget = 4096;                 // steps before everything the guards allow is assumed
  DistanceBox box;

  void found() {
    for (int k = 0; k < 3; k++) {
      box.lo[k] = box.status == DistanceBox::None ? d[k] : std::min(box.lo[k], d[k]);
      box.hi[k] = box.status == DistanceBox::None ? d[k] : std::max(box.hi[k], d[k]);
    }
    box.status = DistanceBox::Bounded;
  }
  void visit(int level, int64_t gap) {
    if (budget-- <= 0) return;
    if (level == 3) {
      if (gap > -bytes_a && gap < bytes_b) found();
      return;
    }
    const int k = order[level];
    const int64_t s = stride[k];
    if (s == 0) {                    // the address does not depend on this axis: every distance is as good as another
      for (int64_t t : {min[k], max[k]}) {
        d[k] = t;
        visit(level + 1, gap);
        if (min[k] == max[k]) break;
      }
      return;
    }
    int64_t rest = std::max(bytes_a, bytes_b);
    for (int l = level + 1; l < 3; l++) rest += stride[order[l]] * std::max(std::abs(min[order[l]]), std::abs(max[order[l]]));
    const int64_t from = std::max(min[k], floor_div(gap - rest, s)), to = std::min(max[k], floor_div(gap + rest, s) + 1);
    for (int64_t t = from; t <= to && budget > 0; t++) {
      d[k] = t;
      visit(level + 1, gap - t * s);
    }
  }
};

Box3 hull_of(const Box3& a, const Box3& b) {
  Box3 h;
  for (int k = 0; k < 3; k++) {
    h.lo[k] = std::min(a.lo[k], b.lo[k]);
    h.hi[k] = std::max(a.hi[k], b.hi[k]);
  }
  return h;
}
}  // namespace

bool same_geometry(const ConcreteAccess& a, const ConcreteAccess& b) {
  return a.gid_affine && b.gid_affine && a.base == b.base && a.extra_lo == b.extra_lo && a.extra_hi == b.extra_hi &&
         std::equal(a.tid_stride, a.tid_stride + 3, b.tid_stride);
}

// From the axis with the smallest stride outwards, each step has to clear everything that the axes inside it can reach.
bool injective(const ConcreteAccess& a, const Box3& box) {
  int64_t reach = a.extra_hi - a.extra_lo;   // bytes from the first to the last one touched by the axes looked at so far
  int order[3] = {0, 1, 2};
  std::sort(order, order + 3, [&](int x, int y) { return std::abs(a.tid_stride[x]) < std::abs(a.tid_stride[y]); });
  for (int k : order) {
    const int64_t n = int64_t(box.hi[k]) - box.lo[k], s = std::abs(a.tid_stride[k]);
    if (n <= 1) continue;
    if (s < reach) return false;
    reach += s * (n - 1);
  }
  return true;
}

void DistanceBox::include(const DistanceBox& o) {
  if (o.status == None || status == Unknown) return;
  if (o.status == Unknown || status == None) {
    *this = o;
    return;
  }
  for (int k = 0; k < 3; k++) {
    lo[k] = std::min(lo[k], o.lo[k]);
    hi[k] = std::max(hi[k], o.hi[k]);
  }
}

DistanceBox distance_between(const ConcreteAccess& a, const ConcreteAccess& b) {
  DistanceBox none, unknown;
  unknown.status = DistanceBox::Unknown;
  if (!a.hull.overlaps(b.hull) || a.guard.empty() || b.guard.empty()) return none;
  if (!a.gid_affine || !b.gid_affine) return unknown;
  if (same_geometry(a, b) && injective(a, hull_of(a.guard, b.guard))) {  // each thread meets itself and nobody else
    DistanceBox itself;
    itself.status = DistanceBox::Bounded;
    return itself;
  }
  Search s;
  for (int k = 0; k < 3; k++) {
    s.min[k] = int64_t(b.guard.lo[k]) - int64_t(a.guard.hi[k] - 1);
    s.max[k] = int64_t(b.guard.hi[k] - 1) - int64_t(a.guard.lo[k]);
    s.stride[k] = a.tid_stride[k];
    // An axis on which both have a single thread at the same place moves nothing, whatever the strides are.
    const bool still = s.min[k] == 0 && s.max[k] == 0;
    if (a.tid_stride[k] != b.tid_stride[k] && !still) return unknown;
  }
  int64_t gap = (int64_t(a.base) + a.extra_lo) - (int64_t(b.base) + b.extra_lo);
  for (int k = 0; k < 3; k++) if (s.min[k] == 0 && s.max[k] == 0) {
    gap += (a.tid_stride[k] - b.tid_stride[k]) * int64_t(a.guard.lo[k]);
    s.stride[k] = 0;
  }
  // Count backwards along axes with negative strides.
  bool flipped[3] = {};
  for (int k = 0; k < 3; k++) {
    if (s.stride[k] >= 0) continue;
    flipped[k] = true;
    s.stride[k] = -s.stride[k];
    const int64_t m = s.min[k];
    s.min[k] = -s.max[k];
    s.max[k] = -m;
  }
  std::sort(s.order, s.order + 3, [&](int x, int y) { return s.stride[x] > s.stride[y]; });
  s.bytes_a = a.extra_hi - a.extra_lo;
  s.bytes_b = b.extra_hi - b.extra_lo;
  s.visit(0, gap);
  DistanceBox r = s.box;
  if (s.budget <= 0) {
    r.status = DistanceBox::Bounded;
    std::copy(s.min, s.min + 3, r.lo);
    std::copy(s.max, s.max + 3, r.hi);
  }
  for (int k = 0; k < 3; k++) {
    if (!flipped[k]) continue;
    const int64_t l = r.lo[k];
    r.lo[k] = -r.hi[k];
    r.hi[k] = -l;
  }
  return r;
}

DistanceBox dependence_between(const analysis::ConcreteFootprint& a, const analysis::ConcreteFootprint& b) {
  DistanceBox all;
  for (const ConcreteAccess& x : a.accesses) {
    for (const ConcreteAccess& y : b.accesses) {
      if (x.mode == Mode::Read && y.mode == Mode::Read) continue;
      if (x.mode == Mode::Atomic && y.mode == Mode::Atomic && x.commutes && y.commutes && x.op == y.op) continue;
      if (all.status == DistanceBox::Unknown) return all;
      all.include(distance_between(x, y));
    }
  }
  return all;
}

Range touched_by(const ConcreteAccess& a, const Box3& box) {
  int64_t lo = int64_t(a.base) + a.extra_lo, hi = int64_t(a.base) + a.extra_hi;
  for (int k = 0; k < 3; k++) {
    const int64_t from = std::max(a.guard.lo[k], box.lo[k]), to = std::min(a.guard.hi[k], box.hi[k]);
    if (from >= to) return {};
    const int64_t s = a.tid_stride[k];
    lo += s >= 0 ? s * from : s * (to - 1);
    hi += s >= 0 ? s * (to - 1) : s * from;
  }
  return {uintptr_t(lo), uintptr_t(hi)};
}

}  // namespace gw::planner
