#include "planner/ranges.h"

#include <algorithm>
#include <cstdlib>

namespace gw::planner {

size_t RangeSet::first_ending_at_or_after(uintptr_t p) const {
  return size_t(std::lower_bound(v_.begin(), v_.end(), p, [](const Range& r, uintptr_t x) { return r.hi < x; }) - v_.begin());
}

void RangeSet::add(Range r) {
  if (r.lo >= r.hi) return;
  const size_t i = first_ending_at_or_after(r.lo);
  size_t j = i;
  while (j < v_.size() && v_[j].lo <= r.hi) {  // merge everything that overlaps or touches
    r = {std::min(r.lo, v_[j].lo), std::max(r.hi, v_[j].hi)};
    j++;
  }
  v_.erase(v_.begin() + ptrdiff_t(i), v_.begin() + ptrdiff_t(j));
  v_.insert(v_.begin() + ptrdiff_t(i), r);
}

void RangeSet::remove(Range r) {
  if (r.lo >= r.hi) return;
  std::vector<Range> kept;
  size_t i = first_ending_at_or_after(r.lo), j = i;
  for (; j < v_.size() && v_[j].lo < r.hi; j++) {
    if (v_[j].lo < r.lo) kept.push_back({v_[j].lo, std::min(r.lo, v_[j].hi)});
    if (v_[j].hi > r.hi) kept.push_back({r.hi, v_[j].hi});
  }
  v_.erase(v_.begin() + ptrdiff_t(i), v_.begin() + ptrdiff_t(j));
  v_.insert(v_.begin() + ptrdiff_t(i), kept.begin(), kept.end());
}

bool RangeSet::contains(Range r) const {
  if (r.lo >= r.hi) return true;
  const size_t i = first_ending_at_or_after(r.hi);
  return i < v_.size() && v_[i].contains(r);
}

bool RangeSet::overlaps(Range r) const {
  if (r.lo >= r.hi) return false;
  for (size_t i = first_ending_at_or_after(r.lo); i < v_.size() && v_[i].lo < r.hi; i++) if (v_[i].overlaps(r)) return true;
  return false;
}

namespace {

struct Axis { int64_t stride; uint64_t n; };
constexpr uint64_t kMaxPieces = 256;         // more holes than this are not worth tracking

// The bytes one dense access writes: a run of bytes per thread, repeated along up to six axes. Runs that touch are merged, what remains is enumerated.
void add_dense(const analysis::ConcreteAccess& a, const uint32_t block[3], RangeSet* out) {
  if (a.guard.empty() || a.extra_hi <= a.extra_lo) return;
  Axis axes[6];
  int n = 0;
  int64_t lo = int64_t(a.base) + a.extra_lo;
  for (int d = 0; d < 3; d++) {
    const uint32_t from = a.guard.lo[d], to = a.guard.hi[d];
    if (a.gid_affine) {
      axes[n++] = {a.tid_stride[d], uint64_t(to - from)};
      lo += a.tid_stride[d] * int64_t(from);
      continue;
    }
    if (from % block[d] || to % block[d]) return;  // blocks cut by the guard: not a product of axes
    axes[n++] = {a.tid_stride[d], block[d]};
    axes[n++] = {a.block_stride[d], uint64_t(to - from) / block[d]};
    lo += a.block_stride[d] * int64_t(from / block[d]);
  }
  for (int i = 0; i < n; i++) {
    if (axes[i].stride >= 0) continue;
    lo += axes[i].stride * int64_t(axes[i].n - 1);  // count from the lowest address
    axes[i].stride = -axes[i].stride;
  }
  std::sort(axes, axes + n, [](const Axis& x, const Axis& y) { return x.stride < y.stride; });
  int64_t run = a.extra_hi - a.extra_lo;
  int i = 0;
  while (i < n && (axes[i].n == 1 || axes[i].stride <= run)) {
    run += axes[i].stride * int64_t(axes[i].n - 1);
    i++;
  }
  uint64_t pieces = 1;
  for (int k = i; k < n; k++) {
    pieces *= axes[k].n;
    if (pieces > kMaxPieces) return;
  }
  for (uint64_t p = 0; p < pieces; p++) {
    int64_t at = lo;
    uint64_t rest = p;
    for (int k = i; k < n; k++) {
      at += axes[k].stride * int64_t(rest % axes[k].n);
      rest /= axes[k].n;
    }
    out->add({uintptr_t(at), uintptr_t(at + run)});
  }
}

}  // namespace

void add_overwritten(const rt::Op& op, const analysis::ConcreteFootprint& fp, RangeSet* out) {
  if (!fp.known) return;
  static constexpr uint32_t kOne[3] = {1, 1, 1};
  switch (op.kind) {
    case rt::OpKind::Launch:
    case rt::OpKind::Copy:
    case rt::OpKind::Copy2D:
    case rt::OpKind::Set: break;
    default: return;                 // hulls and declared spans say where something may be written, not that it is
  }
  const uint32_t* block = op.kind == rt::OpKind::Launch ? op.launch.launch.block : kOne;
  for (const analysis::ConcreteAccess& a : fp.accesses) {
    if (a.mode == analysis::Mode::Write && a.exact && a.affine) add_dense(a, block, out);
  }
}

}  // namespace gw::planner
