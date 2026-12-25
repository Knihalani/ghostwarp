// Footprints of concrete launches: what runs once per launch, on the tables that bind() made. See plan.h for the tables.
#include "analysis/footprint.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "analysis/expr.h"
#include "analysis/plan.h"
#include "base/thread_table.h"

namespace gw::analysis {
namespace {

constexpr int64_t kFar = int64_t(1) << 56;  // no offset is as large as this: beyond it, address arithmetic could wrap

int64_t floor_div(int64_t a, int64_t b) { const int64_t q = a / b; return q - (a % b != 0 && (a % b < 0) != (b < 0)); }
int64_t ceil_div(int64_t a, int64_t b) { return -floor_div(-a, b); }

// The threads that may still pass a guard: every coordinate in [lo, hi].
struct Threads {
  int64_t lo[kIds], hi[kIds];
  bool exact;                        // these are exactly the threads that pass, given by lo and hi of the global ids alone
  bool empty() const { return lo[0] > hi[0] || lo[1] > hi[1] || lo[2] > hi[2] || lo[3] > hi[3] || lo[4] > hi[4] || lo[5] > hi[5]; }
};

struct Bounds { int64_t lo, hi; bool ok; };

// Evaluation of one program for one launch.
class Evaluation {
 public:
  Evaluation(const FootprintPlan& plan, const Program& p, const LaunchValues& v) : p_(p), block_{plan.block.x, plan.block.y, plan.block.z} {
    std::copy(p.values.begin(), p.values.end(), value_);
    for (int a = 0; a < 3; a++) grid_[a] = plan.grid[a] ? plan.grid[a] : v.grid[a];
    if (!p.ops.empty()) run_ops(v);
    for (int a = 0; a < 3; a++) {
      everything_.lo[kIdGid + a] = everything_.lo[kIdTid + a] = everything_.lo[kIdBlock + a] = 0;
      everything_.hi[kIdGid + a] = grid_[a] * block_[a] - 1;
      everything_.hi[kIdTid + a] = block_[a] - 1;
      everything_.hi[kIdBlock + a] = grid_[a] - 1;
    }
    everything_.exact = true;
  }

  // Finds the threads that pass guard g and evaluates everything that its accesses need.
  void enter(uint32_t g) {
    const Guard& guard = p_.guards[g];
    threads_ = everything_;
    failed_ = 0;
    if (guard.condition >= 0) {
      evaluate_variables(guard.early_begin, guard.early_end, threads_);
      const bool some = apply(uint32_t(guard.condition), &threads_);
      if (!some || threads_.empty()) { nobody_ = true; return; }
    }
    nobody_ = threads_.empty();
    if (nobody_) return;
    evaluate_variables(guard.late_begin, guard.late_end, threads_);
    for (uint32_t i = guard.check_begin; i < guard.check_end; i++) {
      const Check& c = p_.checks[i];
      if (!fits(interval(p_.linears[c.linear], threads_), c.bits, c.cast == Expr::SExt)) failed_ |= uint64_t(1) << std::min<uint32_t>(i - guard.check_begin, 63);
    }
  }
  bool nobody() const { return nobody_; }
  const Threads& threads() const { return threads_; }
  int64_t grid(int a) const { return grid_[a]; }

  // Offsets of the first byte of an access from its root, over all threads of the guard. Not ok: unknown.
  Bounds offsets(const PlannedAccess& a) const {
    if (a.checks & failed_) return {0, 0, false};
    Bounds b = interval(p_.linears[a.linear], threads_);
    b.ok = b.ok && b.lo > -kFar && b.hi < kFar;
    return b;
  }
  // The same, for one thread at the origin and without the constant: loops and other variables only.
  Bounds variable_part(const PlannedAccess& a) const {
    const Linear& l = p_.linears[a.linear];
    Bounds b{0, 0, true};
    for (uint32_t i = l.first + l.ids; i < l.first + l.ids + l.vars; i++) b = plus(b, value_[p_.coefs[i].value], variable_[p_.coefs[i].of]);
    return b;
  }
  int64_t constant(const PlannedAccess& a) const { return value_[p_.linears[a.linear].constant]; }
  void strides(const PlannedAccess& a, int64_t (&s)[kIds]) const {
    const Linear& l = p_.linears[a.linear];
    std::fill(s, s + kIds, 0);
    for (uint32_t i = l.first; i < l.first + l.ids; i++) s[p_.coefs[i].of] = value_[p_.coefs[i].value];
  }
  // Do the loops of the access touch every byte between the first and the last? True without loops.
  bool gapless(const PlannedAccess& a) const {
    if (!a.whole_loops) return false;
    const Linear& l = p_.linears[a.linear];
    if (l.vars == 0) return true;
    if (l.vars > 6) return false;
    struct Step { int64_t stride, last; } steps[6];
    int n = 0;
    for (uint32_t i = l.first + l.ids; i < l.first + l.ids + l.vars; i++) {
      const Step s{std::abs(value_[p_.coefs[i].value]), variable_[p_.coefs[i].of].hi};
      int at = n++;
      for (; at > 0 && steps[at - 1].stride > s.stride; at--) steps[at] = steps[at - 1];
      steps[at] = s;
    }
    int64_t window = a.width;
    for (int i = 0; i < n; i++) {
      if (steps[i].last <= 0) continue;
      if (steps[i].stride > window) return false;
      window += steps[i].stride * steps[i].last;
    }
    return true;
  }

 private:
  void run_ops(const LaunchValues& v) {
    bool any_bad = false;
    for (const ValueOp& o : p_.ops) {
      const int64_t a = value_[o.a], b = value_[o.b];
      int64_t r = 0;
      bool bad = false;
      switch (o.code) {
        case ValueOp::SlotZext: r = int64_t(v.slots[o.imm]); break;
        case ValueOp::SlotSext: r = sign_extend(v.slots[o.imm], o.bits / 8); break;
        case ValueOp::Grid: r = grid_[o.imm]; break;
        case ValueOp::AddScaled: bad = __builtin_mul_overflow(b, o.imm, &r) || __builtin_add_overflow(a, r, &r); break;
        case ValueOp::Product: bad = __builtin_mul_overflow(a, b, &r); break;
        case ValueOp::SExt:
        case ValueOp::ZExt: {
          const int s = 64 - o.bits;
          r = o.code == ValueOp::SExt ? int64_t(uint64_t(a) << s) >> s : int64_t(uint64_t(a) << s >> s);
          break;
        }
        case ValueOp::SMax: r = std::max(a, b); break;
        case ValueOp::SMin: r = std::min(a, b); break;
        case ValueOp::UMax: r = uint64_t(a) > uint64_t(b) ? a : b; break;
        case ValueOp::UMin: r = uint64_t(a) < uint64_t(b) ? a : b; break;
        case ValueOp::UDiv: bad = b == 0; r = bad ? 0 : int64_t(uint64_t(a) / uint64_t(b)); break;
        case ValueOp::SDiv: bad = b == 0 || (b == -1 && a == INT64_MIN); r = bad ? 0 : a / b; break;
      }
      value_[o.dst] = r;
      if (bad || any_bad) {  // from the first overflow on, remember which values are meaningless
        if (!any_bad) std::memset(bad_, 0, p_.values.size());
        any_bad = true;
        const bool slot = o.code <= ValueOp::Grid;
        bad_[o.dst] = bad || (!slot && (bad_[o.a] || (o.code != ValueOp::SExt && o.code != ValueOp::ZExt && bad_[o.b])));
      }
    }
    any_bad_ = any_bad;
  }

  static Bounds plus(Bounds r, int64_t c, const Bounds& x) {
    int64_t lo, hi;
    int overflow = __builtin_mul_overflow(c, c >= 0 ? x.lo : x.hi, &lo);  // int: added up without branches
    overflow += __builtin_mul_overflow(c, c >= 0 ? x.hi : x.lo, &hi);
    overflow += __builtin_add_overflow(r.lo, lo, &r.lo);
    overflow += __builtin_add_overflow(r.hi, hi, &r.hi);
    r.ok = r.ok && x.ok && overflow == 0;
    return r;
  }
  Bounds interval(const Linear& l, const Threads& t) const {
    Bounds r{value_[l.constant], value_[l.constant], true};
    const Coef* c = p_.coefs.data() + l.first;
    for (uint32_t i = 0; i < l.ids; i++) r = plus(r, value_[c[i].value], {t.lo[c[i].of], t.hi[c[i].of], true});
    c += l.ids;
    for (uint32_t i = 0; i < l.vars; i++) r = plus(r, value_[c[i].value], variable_[c[i].of]);
    if (any_bad_) {
      r.ok = r.ok && !bad_[l.constant];
      c = p_.coefs.data() + l.first;
      for (uint32_t i = 0; i < uint32_t(l.ids) + l.vars; i++) r.ok = r.ok && !bad_[c[i].value];
    }
    return r;
  }
  static bool fits(const Bounds& b, unsigned bits, bool is_signed) {
    if (!b.ok) return false;
    if (bits >= 64) return true;
    const int64_t size = int64_t(1) << bits;
    return is_signed ? b.lo >= -(size / 2) && b.hi < size / 2 : b.lo >= 0 && b.hi < size;
  }

  void evaluate_variables(uint32_t begin, uint32_t end, const Threads& t) {
    const auto general = [](const Bounds& b) { return Interval{b.lo, b.hi, b.ok}; };
    const auto result = [](const Interval& i) { return Bounds{i.lo, i.hi, i.ok}; };
    for (uint32_t i = begin; i < end; i++) {
      const Variable& v = p_.variables[i];
      Bounds& r = variable_[i];
      if (v.kind == Variable::Range) { r = {v.lo, v.hi, true}; continue; }
      if (v.kind == Variable::Unbounded) { r = {0, 0, false}; continue; }
      const Bounds a = interval(p_.linears[v.a], t);
      if (v.kind == Variable::Counter) { r = {0, std::max<int64_t>(a.hi, 0), a.ok}; continue; }
      if (v.kind == Variable::Cast) { r = result(cast_range(v.op, v.bits, general(a))); continue; }
      const Bounds b = interval(p_.linears[v.b], t);
      switch (v.kind) {
        case Variable::Product: r = result(mul(general(a), general(b))); break;
        case Variable::Quotient: r = result(div_range(v.op, general(a), general(b))); break;
        case Variable::MinMax: r = result(min_max_range(v.op, general(a), general(b))); break;
        default: {  // Remainder
          r = {0, 0, a.ok && b.ok && b.lo > 0 && (a.lo >= 0 || v.op == Expr::SDiv)};
          if (!r.ok) break;
          if (b.lo == b.hi && a.lo >= 0 && a.lo / b.lo == a.hi / b.lo) { r.lo = a.lo % b.lo; r.hi = a.hi % b.lo; break; }
          r.lo = a.lo >= 0 ? 0 : std::max(1 - b.hi, a.lo);
          r.hi = std::min(b.hi - 1, std::max<int64_t>(a.hi, 0));
        }
      }
    }
  }

  // ---- guards. Each function removes threads that cannot pass, and clears t->exact if some that remain may not pass either. False: nobody passes.
  bool apply(uint32_t index, Threads* t) {
    const Condition& c = p_.conditions[index];
    switch (c.kind) {
      case Condition::Atom: return apply_atom(p_.linears[c.linear], t);
      case Condition::Maybe: t->exact = false; return true;
      case Condition::And:
        for (uint32_t i = 0; i < c.count; i++)
          if (!apply(p_.children[c.first + i], t)) return false;
        return true;
      case Condition::Or: return apply_or(c, t);
      case Condition::Fits:
        if (fits(interval(p_.linears[c.linear], *t), c.bits, c.is_signed)) return apply(p_.children[c.first], t);
        t->exact = false;
        return true;
      case Condition::Unsigned: {
        const Bounds x = interval(p_.linears[c.linear], *t), limit = interval(p_.linears[c.limit], *t);
        const int64_t size = int64_t(1) << c.bits;
        if (x.ok && limit.ok && x.hi < size && limit.hi < kFar && x.lo > limit.hi - size) return apply(p_.children[c.first], t);
        t->exact = false;
        return true;
      }
    }
    return true;
  }

  bool apply_atom(const Linear& l, Threads* t) {
    const Bounds all = interval(l, *t);
    if (!all.ok) { t->exact = false; return true; }
    if (all.hi < 0) return false;
    if (all.lo >= 0) return true;
    if (l.vars > 0) t->exact = false;
    int moving = 0;
    const Coef* c = p_.coefs.data() + l.first;
    for (uint32_t i = 0; i < l.ids; i++) moving += value_[c[i].value] != 0 && t->lo[c[i].of] < t->hi[c[i].of];
    if (moving > 1) t->exact = false;
    for (uint32_t i = 0; i < l.ids; i++) {
      const int64_t s = value_[c[i].value];
      const int id = c[i].of;
      if (s == 0) continue;
      // s * id + (the most that the rest can be) >= 0
      const int64_t rest = all.hi - s * (s > 0 ? t->hi[id] : t->lo[id]);
      if (s > 0) t->lo[id] = std::max(t->lo[id], s == 1 ? -rest : ceil_div(-rest, s));
      else t->hi[id] = std::min(t->hi[id], s == -1 ? rest : floor_div(rest, -s));
      if (t->lo[id] > t->hi[id]) return false;
      if (p_.uses_split_ids && !link(id, t)) return false;
    }
    return true;
  }
  // Global ids, positions and blocks bound each other. Called after `id` got tighter.
  bool link(int id, Threads* t) const {
    const int a = id % 3;
    int64_t &glo = t->lo[kIdGid + a], &ghi = t->hi[kIdGid + a], &blo = t->lo[kIdBlock + a], &bhi = t->hi[kIdBlock + a];
    const int64_t n = block_[a];
    if (id >= kIdBlock) {  // whole blocks are a range of global ids: nothing is lost
      glo = std::max(glo, blo * n);
      ghi = std::min(ghi, bhi * n + n - 1);
    } else if (id >= kIdTid) {
      if (blo == bhi) {
        glo = std::max(glo, blo * n + t->lo[id]);
        ghi = std::min(ghi, blo * n + t->hi[id]);
      } else t->exact = false;
      return glo <= ghi;
    }
    if (glo > ghi) return false;
    blo = std::max(blo, glo / n);
    bhi = std::min(bhi, ghi / n);
    if (blo == bhi) {
      t->lo[kIdTid + a] = std::max(t->lo[kIdTid + a], glo - blo * n);
      t->hi[kIdTid + a] = std::min(t->hi[kIdTid + a], ghi - blo * n);
    }
    return true;
  }
  bool apply_or(const Condition& c, Threads* t) {
    Threads sum;
    bool any = false;
    for (uint32_t i = 0; i < c.count; i++) {
      Threads x = *t;
      if (!apply(p_.children[c.first + i], &x) || x.empty()) continue;
      if (!any) { sum = x; any = true; continue; }
      join(&sum, x);
    }
    if (any) *t = sum;
    return any;
  }
  // The smallest box around both. Exact if the boxes differ along one axis of global ids only and leave no gap there, or if one contains the other.
  static void join(Threads* a, const Threads& b) {
    int differ = 0, axis = 0;
    bool a_in_b = true, b_in_a = true;
    for (int i = 0; i < kIds; i++) {
      if (i < kIdTid && (a->lo[i] != b.lo[i] || a->hi[i] != b.hi[i])) { differ++; axis = i; }
      a_in_b &= b.lo[i] <= a->lo[i] && a->hi[i] <= b.hi[i];
      b_in_a &= a->lo[i] <= b.lo[i] && b.hi[i] <= a->hi[i];
    }
    const bool touch = differ == 0 || (differ == 1 && a->lo[axis] <= b.hi[axis] + 1 && b.lo[axis] <= a->hi[axis] + 1);
    const bool exact = (b_in_a && a->exact) || (a_in_b && b.exact) || (touch && a->exact && b.exact);
    for (int i = 0; i < kIds; i++) {
      a->lo[i] = std::min(a->lo[i], b.lo[i]);
      a->hi[i] = std::max(a->hi[i], b.hi[i]);
    }
    a->exact = exact;
  }

  const Program& p_;
  int64_t grid_[3], block_[3];
  bool any_bad_ = false, nobody_ = false;
  uint64_t failed_ = 0;              // checks of the current guard
  Threads everything_, threads_;
  int64_t value_[kMaxValues];
  Bounds variable_[kMaxVariables];
  uint8_t bad_[kMaxValues];
};

// A root with its value in this launch. Without default values, so that arrays of them cost nothing.
struct BoundRoot { uintptr_t address, lo, hi; };  // [lo, hi): the allocation, empty if unknown

BoundRoot bind_root(const Root& r, const LaunchValues& v, FindAllocation find) {
  if (r.global >= 0) {
    const Range& a = v.globals[size_t(r.global)];
    return {a.lo, a.lo, a.hi};
  }
  const uintptr_t address = uintptr_t(v.slots[r.slot]);
  Range a = find(address);
  if (a.size() == 0 && address != 0) a = find(address - 1);  // an end pointer
  return {address, a.lo, a.hi};
}

// The bytes of an access. False: could be anything.
bool hull_of(const BoundRoot& root, const Bounds& offsets, uint32_t width, Range* out) {
  if (!offsets.ok) { *out = {root.lo, root.hi}; return root.lo < root.hi; }
  const Range r{root.address + uintptr_t(offsets.lo), root.address + uintptr_t(offsets.hi) + width};
  const Range clipped{std::max(r.lo, root.lo), std::min(r.hi, root.hi)};
  *out = clipped.size() ? clipped : r;  // never lose a dependence: an access outside of the allocation keeps its bytes
  return true;
}

// Sorted, disjoint ranges in place; touching ones are joined.
uint32_t merge(Range* r, uint32_t n) {
  if (n <= 1) return n;
  if (n <= 16) {
    for (uint32_t i = 1; i < n; i++) {
      const Range x = r[i];
      uint32_t j = i;
      for (; j > 0 && r[j - 1].lo > x.lo; j--) r[j] = r[j - 1];
      r[j] = x;
    }
  } else std::sort(r, r + n, [](const Range& a, const Range& b) { return a.lo < b.lo; });
  uint32_t m = 1;
  for (uint32_t i = 1; i < n; i++) {
    if (r[i].lo <= r[m - 1].hi) r[m - 1].hi = std::max(r[m - 1].hi, r[i].hi);
    else r[m++] = r[i];
  }
  return m;
}

// How threads are laid out along one axis for an address: `count` steps of `stride` bytes.
struct Steps { int64_t stride, count; };

// Do threads that differ in some step touch different bytes, if each touches `window` bytes? A mixed-radix argument.
bool separated(Steps* s, int n, int64_t window) {
  std::sort(s, s + n, [](const Steps& a, const Steps& b) { return a.stride < b.stride; });
  int64_t covered = window;
  for (int i = 0; i < n; i++) {
    if (s[i].count <= 1) continue;
    int64_t reach;
    if (s[i].stride < covered || __builtin_mul_overflow(s[i].stride, s[i].count - 1, &reach) || __builtin_add_overflow(covered, reach, &covered)) return false;
  }
  return true;
}

bool commuting(const ConcreteAccess& a, const ConcreteAccess& b) {
  return a.mode == Mode::Atomic && b.mode == Mode::Atomic && a.commutes && b.commutes && a.op == b.op;
}
bool same_strides(const ConcreteAccess& a, const ConcreteAccess& b) {
  return std::equal(a.tid_stride, a.tid_stride + 3, b.tid_stride) && std::equal(a.block_stride, a.block_stride + 3, b.block_stride);
}

// Which positions in the block and which blocks a guard leaves: tighter than its box of global ids.
struct Extents { int64_t lo[6], hi[6]; };

// What the launches of a plan that agree in Program::keys and the grid have in common: everything but the addresses of the roots. Evaluated once and remembered,
// because a program repeats its launches with the same sizes, on other buffers or the same ones.
struct ShapeKey {
  uint64_t plan = 0;                 // 0: empty
  uint64_t slots[Program::kMaxKeys] = {};
  Dim3 grid;

  bool matches(const FootprintPlan& p, const Program& program, const LaunchValues& v) const {
    if (plan != p.id) return false;
    uint64_t differ = (grid.x ^ v.grid.x) | (grid.y ^ v.grid.y) | (grid.z ^ v.grid.z);
    for (uint32_t i = 0; i < program.nkeys; i++) differ |= slots[i] ^ v.slots[program.keys[i]];
    return differ == 0;
  }
  void set(const FootprintPlan& p, const Program& program, const LaunchValues& v) {
    if (program.nkeys > Program::kMaxKeys) { plan = 0; return; }
    plan = p.id;
    grid = v.grid;
    for (uint32_t i = 0; i < program.nkeys; i++) slots[i] = v.slots[program.keys[i]];
  }
};
constexpr uint32_t kShapes = 16;     // remembered per thread; the plan's id says where

struct Shape {
  ShapeKey key;
  std::vector<ConcreteAccess> accesses;  // base: relative to the root. hull: not set
  std::vector<Bounds> offsets;       // per access
  std::vector<uint16_t> guard_of;    // per access
  std::vector<uint8_t> nobody;       // per access: its guard admits no thread
  std::vector<uint8_t> apart;        // per access: threads that perform only this one do not touch each other's bytes
  std::vector<Extents> extents;      // per guard
};

// Do the threads in `box` and `ids`, which touch bytes [lo, hi) around their position in a, touch different bytes?
bool threads_apart(const ConcreteAccess& a, const Box3& box, const Extents& ids, int64_t lo, int64_t hi, const Dim3& block) {
  if (!a.affine) return box.count() == 1;
  Steps steps[6];
  int m = 0;
  for (int d = 0; d < 3; d++) {
    if (a.block_stride[d] == a.tid_stride[d] * int64_t(block[d])) steps[m++] = {std::abs(a.tid_stride[d]), int64_t(box.hi[d]) - box.lo[d]};
    else {
      steps[m++] = {std::abs(a.tid_stride[d]), ids.hi[d] - ids.lo[d] + 1};
      steps[m++] = {std::abs(a.block_stride[d]), ids.hi[3 + d] - ids.lo[3 + d] + 1};
    }
  }
  return separated(steps, m, hi - lo);
}

// No thread touches bytes that another one writes, commuting atomics excepted.
bool order_free(const std::vector<ConcreteAccess>& accesses, const Shape& shape, const Dim3& block) {
  const size_t n = accesses.size();
  for (size_t w = 0; w < n; w++) {
    const ConcreteAccess& a = accesses[w];
    if (a.mode == Mode::Read || a.hull.size() == 0) continue;
    int64_t lo = a.extra_lo, hi = a.extra_hi;  // what one thread touches near its written bytes
    Box3 box = a.guard;
    Extents ids = shape.extents[shape.guard_of[w]];
    bool alone = true;
    for (size_t i = 0; i < n; i++) {
      const ConcreteAccess& b = accesses[i];
      if (i == w || !a.hull.overlaps(b.hull) || commuting(a, b)) continue;
      if (!a.affine || !b.affine || !same_strides(a, b)) return false;
      const int64_t shift = int64_t(b.base - a.base);
      lo = std::min(lo, shift + b.extra_lo);
      hi = std::max(hi, shift + b.extra_hi);
      for (int d = 0; d < 3; d++) {
        box.lo[d] = std::min(box.lo[d], b.guard.lo[d]);
        box.hi[d] = std::max(box.hi[d], b.guard.hi[d]);
      }
      const Extents& other = shape.extents[shape.guard_of[i]];
      for (int d = 0; d < 6; d++) {
        ids.lo[d] = std::min(ids.lo[d], other.lo[d]);
        ids.hi[d] = std::max(ids.hi[d], other.hi[d]);
      }
      alone = false;
    }
    if (alone ? !shape.apart[w] : !threads_apart(a, box, ids, lo, hi, block)) return false;
  }
  return true;
}

void evaluate(const FootprintPlan& plan, const LaunchValues& v, Shape* out) {
  const Program& p = plan.all;
  Evaluation e(plan, p, v);
  const size_t n = p.accesses.size();
  out->accesses.assign(n, {});
  out->offsets.assign(n, {0, 0, false});
  out->guard_of.assign(n, 0);
  out->nobody.assign(n, 0);
  out->apart.assign(n, 0);
  out->extents.resize(p.guards.size());
  for (uint32_t g = 0; g < p.guards.size(); g++) {
    e.enter(g);
    const Threads& t = e.threads();
    Box3 box;
    if (!e.nobody())
      for (int a = 0; a < 3; a++) {
        box.lo[a] = uint32_t(t.lo[kIdGid + a]);
        box.hi[a] = uint32_t(t.hi[kIdGid + a] + 1);
      }
    std::copy(t.lo + kIdTid, t.lo + kIds, out->extents[g].lo);
    std::copy(t.hi + kIdTid, t.hi + kIds, out->extents[g].hi);
    for (size_t i = 0; i < n; i++) {
      const PlannedAccess& a = p.accesses[i];
      if (a.guard != g) continue;
      ConcreteAccess& c = out->accesses[i];
      c.slot = p.roots[a.root].slot;
      c.global = p.roots[a.root].global;
      c.mode = a.mode;
      c.op = a.op;
      c.commutes = a.commutes;
      c.guard = box;
      out->guard_of[i] = uint16_t(g);
      out->nobody[i] = e.nobody();
      if (e.nobody()) continue;
      const Bounds offsets = out->offsets[i] = e.offsets(a);
      if (offsets.ok) {
        const Bounds extra = e.variable_part(a);
        int64_t s[kIds];
        e.strides(a, s);
        c.base = uintptr_t(e.constant(a));
        c.extra_lo = extra.lo;
        c.extra_hi = extra.hi + a.width;
        c.affine = c.gid_affine = true;
        for (int d = 0; d < 3; d++) {
          const int64_t whole = s[kIdGid + d], width = plan.block[d];
          c.tid_stride[d] = whole + s[kIdTid + d];
          c.block_stride[d] = whole * width + s[kIdBlock + d];
          if (width == 1) c.tid_stride[d] = c.block_stride[d];            // tid is 0: any stride will do, take the one that belongs to a global id
          else if (e.grid(d) == 1) c.block_stride[d] = c.tid_stride[d] * width;
          c.gid_affine &= c.block_stride[d] == c.tid_stride[d] * width;
        }
        c.exact = t.exact && e.gapless(a);
      }
      out->apart[i] = commuting(c, c) || threads_apart(c, box, out->extents[g], c.extra_lo, c.extra_hi, plan.block);
    }
  }
}

// The same for write_hulls(). No vectors: these are looked at on the shortest path of a launch.
struct WriteShape {
  static constexpr uint32_t kMost = 8;
  struct Write { Bounds offsets; uint32_t width; uint16_t root; };
  ShapeKey key;
  uint32_t n = 0;
  Write writes[kMost] = {};
};
// Appends one entry per write that some thread performs.
template <class Out> void evaluate_writes(const FootprintPlan& plan, const LaunchValues& v, Out&& out) {
  const Program& p = plan.writes;
  Evaluation e(plan, p, v);
  for (uint32_t g = 0; g < p.guards.size(); g++) {
    e.enter(g);
    if (e.nobody()) continue;
    for (const PlannedAccess& a : p.accesses)
      if (a.guard == g) out(WriteShape::Write{e.offsets(a), a.width, a.root});
  }
}

}  // namespace

void concretise(const FootprintPlan& plan, const LaunchValues& v, FindAllocation find, ConcreteFootprint* out) {
  out->accesses.clear();
  out->reads.clear();
  out->writes.clear();
  out->known = out->order_free = false;
  if (!plan.known) return;
  const Program& p = plan.all;
  struct Shapes { Shape at[kShapes]; };
  Shape& shape = ThreadTable<Shapes>::get().at[plan.id % kShapes];
  if (!shape.key.matches(plan, p, v)) {
    shape.key.plan = 0;              // in case evaluate() throws
    evaluate(plan, v, &shape);
    shape.key.set(plan, p, v);
  }

  BoundRoot root[kMaxRoots];
  for (size_t i = 0; i < p.roots.size(); i++) root[i] = bind_root(p.roots[i], v, find);
  const size_t n = p.accesses.size();
  out->accesses = shape.accesses;
  out->reads.reserve(n + plan.const_reads.size());
  out->writes.reserve(n);
  for (size_t i = 0; i < n; i++) {
    ConcreteAccess& c = out->accesses[i];
    const PlannedAccess& a = p.accesses[i];
    c.base += root[a.root].address;
    if (shape.nobody[i]) continue;   // the hull stays empty
    if (!hull_of(root[a.root], shape.offsets[i], a.width, &c.hull)) { out->accesses.clear(); out->reads.clear(); out->writes.clear(); return; }
    if (c.hull.size() == 0) continue;
    if (c.mode != Mode::Write) out->reads.push_back(c.hull);  // an atomic operation reads as well
    if (c.mode != Mode::Read) out->writes.push_back(c.hull);
  }
  if (!plan.const_reads.empty() && v.grid.count() != 0)
    for (const ConstRead& r : plan.const_reads) out->reads.push_back({v.globals[r.global].lo + r.lo, v.globals[r.global].lo + r.hi});
  out->reads.resize(merge(out->reads.data(), uint32_t(out->reads.size())));
  out->writes.resize(merge(out->writes.data(), uint32_t(out->writes.size())));
  out->known = true;
  out->order_free = !plan.never_free && order_free(out->accesses, shape, plan.block);
}

int write_hulls(const FootprintPlan& plan, const LaunchValues& v, FindAllocation find, Range* out, uint32_t capacity) {
  if (!plan.known) return -1;
  const Program& p = plan.writes;
  if (p.accesses.empty()) return 0;
  uint32_t n = 0;
  if (p.accesses.size() <= WriteShape::kMost) {
    struct Shapes { WriteShape at[kShapes]; };
    WriteShape& shape = ThreadTable<Shapes>::get().at[plan.id % kShapes];
    if (!shape.key.matches(plan, p, v)) {
      shape.n = 0;
      evaluate_writes(plan, v, [&](const WriteShape::Write& w) { shape.writes[shape.n++] = w; });
      shape.key.set(plan, p, v);
    }
    Range hull[WriteShape::kMost];
    for (; n < shape.n; n++) {
      const WriteShape::Write& w = shape.writes[n];
      if (!hull_of(bind_root(p.roots[w.root], v, find), w.offsets, w.width, &hull[n])) return -1;
    }
    n = merge(hull, n);
    if (n > capacity) return -1;
    std::copy(hull, hull + n, out);
    return int(n);
  }
  alignas(Range) char memory[kMaxAccesses * sizeof(Range)];  // not worth clearing
  Range* const hull = reinterpret_cast<Range*>(memory);
  bool known = true;
  evaluate_writes(plan, v, [&](const WriteShape::Write& w) { known = known && hull_of(bind_root(p.roots[w.root], v, find), w.offsets, w.width, &hull[n++]); });
  if (!known) return -1;
  n = merge(hull, n);
  if (n > capacity) return -1;
  std::copy(hull, hull + n, out);
  return int(n);
}

double launch_cost(const FootprintPlan& plan, const LaunchValues& v) {
  if (plan.cost.empty()) return std::numeric_limits<double>::quiet_NaN();
  double stack[kMaxCostStack];
  int n = 0;
  for (const CostOp& o : plan.cost) {
    double* const top = stack + n - 1;
    switch (o.code) {
      case CostOp::Const: stack[n++] = o.imm; break;
      case CostOp::Slot: stack[n++] = o.is_signed ? double(sign_extend(v.slots[o.index], o.bits / 8)) : double(v.slots[o.index]); break;
      case CostOp::Grid: stack[n++] = v.grid[int(o.index)]; break;
      case CostOp::Add: top[-1] += top[0]; n--; break;
      case CostOp::Mul: top[-1] *= top[0]; n--; break;
      case CostOp::Max: top[-1] = std::max(top[-1], top[0]); n--; break;
      case CostOp::Min: top[-1] = std::min(top[-1], top[0]); n--; break;
      case CostOp::Div: top[-1] = top[0] == 0 ? 0 : std::trunc(top[-1] / top[0]); n--; break;
      case CostOp::Low: {
        const double size = std::ldexp(1.0, o.bits);
        top[0] -= std::floor(top[0] / size) * size;
        if (o.is_signed && top[0] >= size / 2) top[0] -= size;
        break;
      }
    }
  }
  double threads = double(plan.block.count());
  for (int a = 0; a < 3; a++) threads *= plan.grid[a] ? plan.grid[a] : v.grid[a];
  return std::max(stack[0], 0.0) * threads;
}

void concretise_once(const Footprint& f, const KernelInfo& k, const GwLaunch& launch, std::span<const Range> globals, FindAllocation find, ConcreteFootprint* out) {
  const Dim3 grid(launch.grid[0], launch.grid[1], launch.grid[2]), block(launch.block[0], launch.block[1], launch.block[2]);
  std::vector<uint64_t> slots(k.slots.size());
  load_slots(k, launch.params, globals, slots.data());
  concretise(*bind(f, {}, k, grid, block, launch.dynamic_shared), {slots.data(), globals, grid}, find, out);
}

bool ConcreteAccess::same_as(const ConcreteAccess& o) const {
  return affine && o.affine && base == o.base && std::equal(tid_stride, tid_stride + 3, o.tid_stride) && std::equal(block_stride, block_stride + 3, o.block_stride) &&
         extra_lo == o.extra_lo && extra_hi == o.extra_hi && guard == o.guard;
}

// ---- conflicts between launches -------------------------------------------------------------------------------------------------------------

namespace {
// The bytes of an access modulo `period`: one interval [lo, hi), not reduced. False if the access is not of that form: every stride must be a multiple of the
// period or belong to the interval. The strides of different launches refer to their own block sizes, but bytes are bytes.
bool residues(const ConcreteAccess& a, int64_t period, int64_t* lo, int64_t* hi) {
  *lo = a.extra_lo;
  *hi = a.extra_hi;
  if (!a.gid_affine) return false;
  for (int d = 0; d < 3; d++) {
    const int64_t s = a.tid_stride[d], first = a.guard.lo[d], last = int64_t(a.guard.hi[d]) - 1;
    if (s % period == 0) continue;
    *lo += s > 0 ? s * first : s * last;
    *hi += s > 0 ? s * last : s * first;
  }
  return *hi - *lo <= period;
}
bool interleaved(const ConcreteAccess& a, const ConcreteAccess& b, int64_t period) {
  int64_t alo, ahi, blo, bhi;
  if (!residues(a, period, &alo, &ahi) || !residues(b, period, &blo, &bhi)) return false;
  // Distance from the start of a to the start of b, in [0, period).
  int64_t d = (int64_t(b.base - a.base) + blo - alo) % period;
  if (d < 0) d += period;
  return d >= ahi - alo && d + (bhi - blo) <= period;
}
// Proven to touch no common byte although their hulls overlap: columns of a matrix, fields of an array of structures.
bool disjoint(const ConcreteAccess& a, const ConcreteAccess& b) {
  for (const ConcreteAccess* x : {&a, &b})
    for (const int64_t s : x->tid_stride)
      if (s != 0 && s != INT64_MIN && interleaved(a, b, std::abs(s))) return true;
  return false;
}
bool any_overlap(const std::vector<Range>& a, const std::vector<Range>& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (a[i].overlaps(b[j])) return true;
    if (a[i].hi <= b[j].hi) i++;
    else j++;
  }
  return false;
}
// Does w write bytes that r reads other than through its accesses? Those are its Const slots: they are in `reads` only.
bool writes_constants(const ConcreteFootprint& w, const ConcreteFootprint& r) {
  for (const Range& x : r.reads)
    for (uintptr_t at = x.lo; at < x.hi;) {  // walk over the pieces of x that no access covers
      uintptr_t next = x.hi;
      bool covered = false;
      for (const ConcreteAccess& c : r.accesses) {
        if (c.mode == Mode::Write || c.hull.size() == 0) continue;
        if (c.hull.lo <= at && at < c.hull.hi) { next = c.hull.hi; covered = true; break; }
        if (c.hull.lo > at) next = std::min(next, c.hull.lo);
      }
      if (!covered)
        for (const Range& y : w.writes)
          if (y.overlaps({at, next})) return true;
      at = next;
    }
  return false;
}
}  // namespace

bool conflict(const ConcreteFootprint& a, const ConcreteFootprint& b) {
  if (!a.known || !b.known) return true;
  if (!any_overlap(a.writes, b.writes) && !any_overlap(a.writes, b.reads) && !any_overlap(a.reads, b.writes)) return false;
  if (writes_constants(a, b) || writes_constants(b, a)) return true;
  for (const ConcreteAccess& x : a.accesses)
    for (const ConcreteAccess& y : b.accesses) {
      if ((x.mode == Mode::Read && y.mode == Mode::Read) || !x.hull.overlaps(y.hull) || commuting(x, y)) continue;
      if (!disjoint(x, y)) return true;
    }
  return false;
}

}  // namespace gw::analysis
