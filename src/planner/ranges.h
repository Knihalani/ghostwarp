// ranges.h - sets of bytes and what an operation surely overwrites. Private to the planner and its passes.
#pragma once
#include <vector>

#include "analysis/footprint.h"
#include "runtime/op.h"

namespace gw::planner {

// A set of addresses as sorted, disjoint, non-adjacent ranges.
class RangeSet {
 public:
  void add(Range r);
  void remove(Range r);
  bool contains(Range r) const;      // every byte of r; true for an empty r
  bool overlaps(Range r) const;
  bool empty() const { return v_.empty(); }
  void clear() { v_.clear(); }
  const std::vector<Range>& ranges() const { return v_; }

 private:
  size_t first_ending_at_or_after(uintptr_t p) const;
  std::vector<Range> v_;
};

// Adds the bytes that `op` certainly overwrites, whatever happens inside it: unconditional writes that leave no holes. Never adds too much.
void add_overwritten(const rt::Op& op, const analysis::ConcreteFootprint& fp, RangeSet* out);

// Everything: the range for "could be anywhere".
inline constexpr Range kAllMemory{0, ~uintptr_t(0)};

}  // namespace gw::planner
