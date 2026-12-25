// distance.h - which threads of two launches touch common bytes, from addresses alone. Private to the planner and its passes.
#pragma once
#include <cstdint>

#include "analysis/footprint.h"

namespace gw::planner {

// All pairs (g, g + d) of global ids such that access a of thread g and access b of thread g + d share a byte satisfy lo <= d <= hi, per axis.
struct DistanceBox {
  enum Status : uint8_t {
    None,                            // no common byte
    Bounded,                         // lo and hi hold
    Unknown,                         // addresses are not affine in the global id: any thread may meet any other
  } status = None;
  int64_t lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
  bool zero() const { return status == None || (status == Bounded && !lo[0] && !hi[0] && !lo[1] && !hi[1] && !lo[2] && !hi[2]); }
  bool zero(int axis) const { return status == None || (status == Bounded && !lo[axis] && !hi[axis]); }
  void include(const DistanceBox& o);
};

// The same bytes for the same global id, guards aside.
bool same_geometry(const analysis::ConcreteAccess& a, const analysis::ConcreteAccess& b);
// Different threads of `box` touch different bytes through this access. False if that cannot be seen from the strides.
bool injective(const analysis::ConcreteAccess& a, const Box3& box);

DistanceBox distance_between(const analysis::ConcreteAccess& a, const analysis::ConcreteAccess& b);

// Distances from launch a to launch b, submitted later, over all pairs of accesses that must keep their order: at least one writes, and they are not
// atomics that commute. Both footprints must be known.
DistanceBox dependence_between(const analysis::ConcreteFootprint& a, const analysis::ConcreteFootprint& b);

// The bytes that the threads of `box` touch through the access; empty if none. Affine accesses only. Not clipped, not necessarily all touched.
Range touched_by(const analysis::ConcreteAccess& a, const Box3& box);

}  // namespace gw::planner
