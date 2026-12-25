// window.cpp - from a stretch of the log to a graph: footprints with the real arguments, dependences from addresses.
#include "planner/window.h"

#include <algorithm>
#include <cstring>
#include <map>

#include "planner/knowledge.h"
#include "runtime/arena.h"

namespace gw::planner {
namespace {

using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using analysis::Mode;
using rt::OpKind;

// A plain operation on [p, p + bytes), or on `height` rows of it: one access by a single thread per row.
void add_span(ConcreteFootprint* fp, const void* p, size_t bytes, Mode mode, size_t pitch = 0, size_t height = 1) {
  if (!bytes || !height) return;
  ConcreteAccess a;
  a.base = uintptr_t(p);
  a.extra_hi = int64_t(bytes);
  a.tid_stride[1] = a.block_stride[1] = int64_t(pitch);
  a.guard = {{0, 0, 0}, {1, uint32_t(height), 1}};
  a.hull = {a.base, a.base + pitch * (height - 1) + bytes};
  a.mode = mode;
  a.affine = a.gid_affine = a.exact = true;
  (mode == Mode::Read ? fp->reads : fp->writes).push_back(a.hull);
  fp->accesses.push_back(a);
}

void sort_and_merge(std::vector<Range>* v) {
  std::sort(v->begin(), v->end(), [](const Range& a, const Range& b) { return a.lo < b.lo; });
  size_t n = 0;
  for (const Range& r : *v) {
    if (r.lo >= r.hi) continue;
    if (n && r.lo <= (*v)[n - 1].hi) (*v)[n - 1].hi = std::max((*v)[n - 1].hi, r.hi);
    else (*v)[n++] = r;
  }
  v->resize(n);
}

void reset(ConcreteFootprint* fp) {
  fp->known = fp->order_free = false;
  fp->accesses.clear();
  fp->reads.clear();
  fp->writes.clear();
}

// Footprint of everything that is neither a launch nor a loop.
void describe_simple(const rt::Op& op, ConcreteFootprint* fp) {
  reset(fp);
  fp->known = true;
  switch (op.kind) {
    case OpKind::Copy:
      add_span(fp, op.copy.src, op.copy.bytes, Mode::Read);
      add_span(fp, op.copy.dst, op.copy.bytes, Mode::Write);
      break;
    case OpKind::Copy2D:  // copy.bytes is the width of a row
      add_span(fp, op.copy.src, op.copy.bytes, Mode::Read, op.copy.spitch, op.copy.height);
      add_span(fp, op.copy.dst, op.copy.bytes, Mode::Write, op.copy.dpitch, op.copy.height);
      break;
    case OpKind::Set: add_span(fp, op.set.dst, op.set.count * op.set.value_bytes, Mode::Write); break;
    case OpKind::Native:
      for (uint32_t i = 0; i < op.native.nspans; i++) {
        const gwSpan& s = op.native.spans[i];
        if (s.mode & GW_READ) add_span(fp, s.p, s.bytes, Mode::Read);
        if (s.mode & GW_WRITE) add_span(fp, s.p, s.bytes, Mode::Write);
      }
      break;
    case OpKind::Unregister:         // the host owns this memory: from now on it may look without asking
      if (const Range r = rt::arena_range(uintptr_t(op.free.p)); r.size()) add_span(fp, reinterpret_cast<void*>(r.lo), r.size(), Mode::Read);
      [[fallthrough]];
    case OpKind::Free:               // conflicts with every use of the allocation
      if (const Range r = rt::arena_range(uintptr_t(op.free.p)); r.size()) add_span(fp, reinterpret_cast<void*>(r.lo), r.size(), Mode::Write);
      break;
    case OpKind::EventRecord:        // completion marks follow from the order in which the log retires
    case OpKind::EventWait: break;
    default: fp->known = false;
  }
  sort_and_merge(&fp->reads);
  sort_and_merge(&fp->writes);
}

// Does the value of the expression depend on a slot that moves?
bool mentions(const analysis::Expr& e, const std::vector<int64_t>& step) {
  if (e.kind == analysis::Expr::Sym) return e.c >= 0 && size_t(e.c) < step.size() && step[size_t(e.c)];
  return std::any_of(e.s.begin(), e.s.end(), [&](const analysis::Expr& x) { return mentions(x, step); });
}

// Dependence candidates from addresses. Every byte range seen so far knows its last writer and who read it since.
class AccessMap {
 public:
  using Id = PendingGraph::Id;
  void read(Range r, Id who, std::vector<Id>* deps) {
    for_segments(r, [&](Segment& s) {
      if (s.writer != kNobody) deps->push_back(s.writer);
      s.readers.push_back(who);
    });
  }
  void write(Range r, Id who, std::vector<Id>* deps) {
    for_segments(r, [&](Segment& s) {
      if (s.writer != kNobody) deps->push_back(s.writer);
      deps->insert(deps->end(), s.readers.begin(), s.readers.end());
      s.readers.clear();
      s.writer = who;
    });
  }
  void clear() { map_.clear(); }

 private:
  static constexpr Id kNobody = ~Id(0);
  struct Segment { uintptr_t hi; Id writer = kNobody; std::vector<Id> readers; };
  std::map<uintptr_t, Segment> map_;  // by lowest address; segments do not overlap

  // Cuts the segment that contains p, so that p becomes a segment boundary.
  void cut(uintptr_t p) {
    auto it = map_.upper_bound(p);
    if (it == map_.begin()) return;
    --it;
    if (it->first == p || it->second.hi <= p) return;
    Segment upper = it->second;
    it->second.hi = p;
    map_.emplace_hint(std::next(it), p, std::move(upper));
  }
  template <class F> void for_segments(Range r, const F& f) {
    if (r.lo >= r.hi) return;
    cut(r.lo);
    cut(r.hi);
    uintptr_t at = r.lo;
    auto it = map_.lower_bound(r.lo);
    while (at < r.hi) {
      if (it == map_.end() || it->first > at) {  // a gap: nobody has been here
        const uintptr_t end = it == map_.end() ? r.hi : std::min(r.hi, it->first);
        it = map_.emplace_hint(it, at, Segment{end});
      }
      f(it->second);
      at = it->second.hi;
      ++it;
    }
  }
};

FootprintFn& test_footprints() { static FootprintFn* f = new FootprintFn; return *f; }

}  // namespace

void set_footprints_for_tests(FootprintFn fn) { test_footprints() = std::move(fn); }

void footprint_of_plan(const rt::LaunchOp& op, const uint64_t* slots, ConcreteFootprint* out) {
  if (const FootprintFn& fn = test_footprints()) {
    fn(op, slots, out);
    return;
  }
  if (!op.plan->footprint) {
    reset(out);
    return;
  }
  const Dim3 grid(op.launch.grid[0], op.launch.grid[1], op.launch.grid[2]);
  analysis::concretise(*op.plan->footprint, {slots, op.plan->globals, grid}, rt::arena_range, out);
}

double plain_cost(const rt::Op& op) {
  switch (op.kind) {
    case OpKind::Launch: return Knowledge::get().plain_ns(*op.launch.plan, op.launch.launch);
    case OpKind::Copy: return bulk_ns(op.copy.bytes);
    case OpKind::Copy2D: return bulk_ns(op.copy.bytes * op.copy.height);
    case OpKind::Set: return bulk_ns(op.set.count * op.set.value_bytes);
    case OpKind::LaunchLoop: {
      double ns = 0;
      LoopLaunch l;
      for (uint32_t k = 0; k < op.loop->period; k++) {
        l.set(*op.loop, 0, k);
        const double one = Knowledge::get().plain_ns(*l.op.plan, l.op.launch);
        if (one <= 0) return 0;
        ns += one;
      }
      return ns * double(op.loop->iters) * double(op.loop->reps);
    }
    default: return 0;
  }
}

bool has_host_effects(const rt::Op& op) {
  if (op.kind == OpKind::Launch) return op.launch.plan->info->host_visible_effects;
  if (op.kind != OpKind::LaunchLoop) return false;
  for (uint32_t k = 0; k < op.loop->period; k++) if (op.loop->body[k].plan->info->host_visible_effects) return true;
  return false;
}

bool host_may_watch(Range r) {
  rt::AllocInfo a;
  return !rt::arena_find(r.lo, &a) || !a.range.contains(r) || (a.flags & GW_MEM_HOST);
}

GwLaunch launch_of(const jit::LaunchPlan& plan, const void* params) {
  GwLaunch l;
  l.params = params;
  for (int a = 0; a < 3; a++) {
    l.grid[a] = plan.grid[a];
    l.block[a] = plan.block[a];
  }
  l.nblocks = plan.grid.count();
  l.threads_per_block = uint32_t(plan.block.count());
  l.shared_bytes = plan.shared_bytes;
  l.dynamic_shared = (plan.info->static_shared + 15) & ~15u;  // dynamic shared memory starts behind the static part
  l.plan = &plan;
  return l;
}

void LoopLaunch::set(const rt::LaunchLoop& loop, uint64_t iter, uint32_t k) {
  const rt::LaunchLoop::Item& item = loop.body[k];
  uint64_t words[GW_FAST_WORDS] = {};
  for (uint32_t w = 0; w < item.nwords; w++) words[w] = item.first[w] + iter * uint64_t(item.stride[w]);
  std::memcpy(params, words, sizeof words);
  std::memset(params + sizeof words, 0, sizeof params - sizeof words);
  op.plan = item.plan;
  op.launch = launch_of(*item.plan, params);
}

// Three iterations are enough to show that a slot moves in a straight line: carries between the halves of a parameter word happen at a steady rate, so if
// first, second and last iteration lie on one line, all of them do.
BodyMotion motion_of(const rt::LaunchLoop& loop, uint32_t k) {
  const jit::LaunchPlan& plan = *loop.body[k].plan;
  const KernelInfo& info = *plan.info;
  const size_t n = info.slots.size();
  auto at = [&](uint64_t iter) {
    LoopLaunch l;
    l.set(loop, iter, k);
    std::vector<uint64_t> v(n);
    load_slots(info, l.params, plan.globals, v.data());
    return v;
  };
  BodyMotion m;
  m.slots = at(0);
  m.step.assign(n, 0);
  m.only_bases_move = true;
  if (loop.iters < 2) return m;
  const std::vector<uint64_t> second = at(1), last = at(loop.iters - 1);
  for (size_t s = 0; s < n; s++) {
    const uint32_t bytes = info.slots[s].size;
    const int64_t from = sign_extend(m.slots[s], bytes), to = sign_extend(last[s], bytes);
    m.step[s] = sign_extend(second[s], bytes) - from;
    m.only_bases_move &= __int128(to) - from == __int128(m.step[s]) * int64_t(loop.iters - 1);
    // Hulls are clipped to the allocation of the root, so it has to be the same one from start to end.
    if (m.step[s] && info.slots[s].kind == ParamKind::Pointer) m.only_bases_move &= rt::arena_range(m.slots[s]) == rt::arena_range(last[s]);
  }
  for (const analysis::Access& a : plan.summary->footprint.accesses) m.only_bases_move &= !mentions(a.offset, m.step) && !mentions(a.guard, m.step);
  return m;
}

std::unique_ptr<PendingGraph::Impl::Item> PendingGraph::Impl::new_item(uint64_t seq) {
  std::unique_ptr<Item> item;
  if (spare.empty()) {
    item = std::make_unique<Item>();
  } else {
    item = std::move(spare.back());
    spare.pop_back();
  }
  reset(&item->fp);
  item->slots.clear();
  item->plain_ns = 0;
  item->seq = seq;
  item->group = item->expansion = kNone;
  item->killed_by = "";
  item->repeatable = false;
  return item;
}

void PendingGraph::Impl::clear() {
  for (auto& i : items) spare.push_back(std::move(i));
  items.clear();
  nodes.clear();
  groups.clear();
  expansions.clear();
  reach.clear();
  pred_begin.clear();
  succ_begin.clear();
  pred_list.clear();
  succ_list.clear();
}

// Slot values as they will be when the launch runs. A constant that an earlier operation of the window writes is taken from that operation if it is a copy
// whose bytes are known already; otherwise the launch cannot be planned yet.
bool PendingGraph::Impl::load_slots_ahead(const rt::Op&, const jit::LaunchPlan& plan, const void* params, std::vector<uint64_t>* slots) const {
  const KernelInfo& info = *plan.info;
  slots->resize(info.slots.size());
  load_slots(info, params, plan.globals, slots->data());
  for (size_t s = 0; s < info.slots.size(); s++) {
    const Slot& slot = info.slots[s];
    if (slot.source != Slot::Const) continue;
    const uintptr_t lo = plan.globals[slot.index].lo + slot.offset;
    const Range bytes{lo, lo + slot.size};
    for (size_t j = nodes.size(); j-- > 0;) {  // the last writer decides
      const ConcreteFootprint& fp = *nodes[j].fp;
      const bool writes = !fp.known || std::any_of(fp.writes.begin(), fp.writes.end(), [&](const Range& w) { return w.overlaps(bytes); });
      if (!writes) continue;
      const rt::Op& w = *nodes[j].op;
      if (w.kind != OpKind::Copy || !w.staged || !fp.writes[0].contains(bytes)) return false;
      uint64_t v = 0;
      std::memcpy(&v, static_cast<const char*>(w.copy.src) + (lo - uintptr_t(w.copy.dst)), slot.size);
      (*slots)[s] = v;
      break;
    }
  }
  return true;
}

// Hulls over all iterations. If only pointers move, and only as plain bases of accesses, the hull of a linear motion is spanned by its ends. Otherwise the
// iterations are evaluated one by one, as long as there are not too many.
void PendingGraph::Impl::describe_loop(const rt::LaunchLoop& loop, Item* item, bool* fence) {
  constexpr uint64_t kMaxEvaluated = 2048;
  ConcreteFootprint& all = item->fp;
  ConcreteFootprint first, last;
  all.known = item->repeatable = true;
  if (!loop.iters || !loop.reps) return;
  std::vector<Range> constants;
  for (uint32_t k = 0; k < loop.period && all.known; k++) {
    const jit::LaunchPlan& plan = *loop.body[k].plan;
    item->repeatable &= !plan.info->host_visible_effects;
    for (const Slot& s : plan.info->slots) {
      if (s.source == Slot::Const) constants.push_back({plan.globals[s.index].lo + s.offset, plan.globals[s.index].lo + s.offset + s.size});
    }
    const BodyMotion motion = motion_of(loop, k);
    auto footprint_at = [&](uint64_t iter, ConcreteFootprint* out) {
      LoopLaunch l;
      l.set(loop, iter, k);
      std::vector<uint64_t> now = motion.slots;  // Const slots stay what they are
      for (size_t s = 0; s < now.size(); s++) if (plan.info->slots[s].source == Slot::Param) now[s] = load_slot(plan.info->slots[s], l.params, plan.globals);
      footprint_of_plan(l.op, now.data(), out);
      item->repeatable &= out->known && out->order_free;
      return out->known;
    };
    if (motion.only_bases_move) {
      // An access that moves in a straight line stays between its first and its last place.
      all.known = footprint_at(0, &first) && footprint_at(loop.iters - 1, &last) && first.accesses.size() == last.accesses.size();
      for (size_t i = 0; i < first.accesses.size() && all.known; i++) {
        const ConcreteAccess &x = first.accesses[i], &y = last.accesses[i];
        const Range span{std::min(x.hull.lo, y.hull.lo), std::max(x.hull.hi, y.hull.hi)};
        if (x.mode != Mode::Write) all.reads.push_back(span);
        if (x.mode != Mode::Read) all.writes.push_back(span);
      }
    } else if (loop.iters > kMaxEvaluated) {
      all.known = false;
    } else {
      for (uint64_t i = 0; i < loop.iters && all.known; i++) {
        all.known = footprint_at(i, &first);
        all.reads.insert(all.reads.end(), first.reads.begin(), first.reads.end());
        all.writes.insert(all.writes.end(), first.writes.begin(), first.writes.end());
        if (all.reads.size() > 4096) sort_and_merge(&all.reads);
        if (all.writes.size() > 4096) sort_and_merge(&all.writes);
      }
    }
  }
  if (!all.known) {
    *fence |= !constants.empty();
    all.reads.clear();
    all.writes.clear();
    return;
  }
  sort_and_merge(&all.writes);
  for (const Range& c : constants) for (const Range& w : all.writes) *fence |= w.overlaps(c);
  all.reads.insert(all.reads.end(), constants.begin(), constants.end());
  sort_and_merge(&all.reads);
}

bool PendingGraph::Impl::add(const rt::Op& op, uint64_t seq) {
  std::unique_ptr<Item> item = new_item(seq);
  Node n{&op, &item->fp, nullptr, nullptr, State::Pending, false};
  switch (op.kind) {
    case OpKind::Launch:
      if (!load_slots_ahead(op, *op.launch.plan, op.launch.launch.params, &item->slots)) return spare.push_back(std::move(item)), false;
      footprint_of_plan(op.launch, item->slots.data(), &item->fp);
      item->repeatable = item->fp.known && item->fp.order_free && !op.launch.plan->info->host_visible_effects;
      n.kernel = op.launch.plan->kernel;
      n.slots = item->slots.data();
      break;
    case OpKind::LaunchLoop:
      for (uint32_t k = 0; k < op.loop->period; k++) {
        std::vector<uint64_t> slots;
        const rt::LaunchLoop::Item& b = op.loop->body[k];
        LoopLaunch l;
        l.set(*op.loop, 0, k);
        std::vector<uint64_t> now(b.plan->info->slots.size());
        load_slots(*b.plan->info, l.params, b.plan->globals, now.data());
        // A pending copy to one of its constants: plan the loop when the copy has run.
        if (!load_slots_ahead(op, *b.plan, l.params, &slots) || slots != now) return spare.push_back(std::move(item)), false;
      }
      describe_loop(*op.loop, item.get(), &n.fence);
      break;
    case OpKind::HostFn: n.fence = true; break;  // unknown footprint
    case OpKind::EventRecord:
      describe_simple(op, &item->fp);
      n.fence = op.event_timing != 0;
      item->repeatable = true;
      break;
    default:
      describe_simple(op, &item->fp);
      item->repeatable = op.kind != OpKind::Native;
  }
  item->plain_ns = plain_cost(op);
  nodes.push_back(n);
  items.push_back(std::move(item));
  return true;
}

void PendingGraph::Impl::link() {
  const uint32_t n = uint32_t(nodes.size());
  reach_words = (n + 63) / 64;
  reach.assign(size_t(n) * reach_words, 0);
  pred_begin.assign(n + 1, 0);
  pred_list.clear();
  AccessMap map;
  std::vector<Id> deps;
  Id barrier = kNone;                // the last node on which everything after it depends
  for (Id i = 0; i < n; i++) {
    const Node& node = nodes[i];
    deps.clear();
    if (node.state == State::Dead) {  // will not run: orders nothing
      pred_begin[i] = uint32_t(pred_list.size());
      continue;
    }
    if (node.fence || !node.fp->known) {
      for (Id j = barrier == kNone ? 0 : barrier; j < i; j++) deps.push_back(j);
      barrier = i;
      map.clear();
    } else {
      if (barrier != kNone) deps.push_back(barrier);
      for (const Range& r : node.fp->reads) map.read(r, i, &deps);
      for (const Range& r : node.fp->writes) map.write(r, i, &deps);
    }
    // Latest first: whatever is reachable through a later predecessor needs no edge of its own.
    std::sort(deps.begin(), deps.end(), std::greater<>());
    uint64_t* row = &reach[size_t(i) * reach_words];
    pred_begin[i] = uint32_t(pred_list.size());
    for (Id d : deps) {
      if (d >= i || (row[d / 64] >> (d % 64) & 1)) continue;
      const uint64_t* other = &reach[size_t(d) * reach_words];
      for (uint32_t w = 0; w <= d / 64; w++) row[w] |= other[w];
      row[d / 64] |= uint64_t(1) << (d % 64);
      pred_list.push_back(d);
    }
  }
  pred_begin[n] = uint32_t(pred_list.size());
  succ_begin.assign(n + 1, 0);
  for (Id p : pred_list) succ_begin[p + 1]++;
  for (uint32_t i = 0; i < n; i++) succ_begin[i + 1] += succ_begin[i];
  succ_list.resize(pred_list.size());
  std::vector<uint32_t> at(succ_begin.begin(), succ_begin.end());
  for (Id i = 0; i < n; i++) for (uint32_t e = pred_begin[i]; e < pred_begin[i + 1]; e++) succ_list[at[pred_list[e]]++] = i;
}

}  // namespace gw::planner
