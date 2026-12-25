// graph.cpp - what passes can ask and change. How a graph comes about is in window.cpp.
#include "planner/graph.h"

#include <algorithm>
#include <cstring>

#include "planner/knowledge.h"
#include "planner/window.h"
#include "runtime/arena.h"

namespace gw::planner {
namespace {

using rt::OpKind;

gwResult refuse(gwResult code, std::string why) { return set_error({code, std::move(why)}); }

bool sorted_and_valid(std::span<const PendingGraph::Id> set, uint32_t n) {
  if (set.empty() || set.back() >= n) return false;
  for (size_t i = 1; i < set.size(); i++) if (set[i - 1] >= set[i]) return false;
  return true;
}

}  // namespace

// ---- observing ------------------------------------------------------------------------------------------------------------

RangeSet PendingGraph::Impl::live_parts(Range r, Id i, uint32_t skip) const {
  RangeSet open;                     // bytes whose fate is still undecided
  RangeSet live;
  open.add(r);
  RangeSet overwritten;
  for (Id j = i + 1; j < nodes.size() && !open.empty(); j++) {
    const Node& n = nodes[j];
    const bool skipped = skip != kNone && items[j]->group == skip && n.op->kind != OpKind::Free;  // what a group frees is gone, too
    if (n.state == State::Dead || skipped) continue;
    if (!n.fp->known) {              // a loop or launch that may read anything
      for (const Range& x : open.ranges()) live.add(x);
      return live;
    }
    if (n.op->kind == OpKind::Free) {
      for (const Range& w : n.fp->writes) open.remove(w);
      continue;
    }
    for (const Range& x : n.fp->reads) {
      if (!open.overlaps(x)) continue;
      const std::vector<Range> before = open.ranges();
      for (const Range& o : before) live.add({std::max(o.lo, x.lo), std::min(o.hi, x.hi)});
      open.remove(x);
    }
    overwritten.clear();
    add_overwritten(*n.op, *n.fp, &overwritten);
    for (const Range& w : overwritten.ranges()) open.remove(w);
  }
  for (const Range& x : open.ranges()) live.add(x);  // still allocated at the end of the window
  return live;
}

uint64_t PendingGraph::Impl::signature(std::span<const Id> set, std::vector<uintptr_t>* bases) const {
  std::vector<uintptr_t> local;
  if (!bases) bases = &local;
  bases->clear();
  uint64_t h = set.size();
  auto add = [&](uint64_t v) { h = hash_combine(h, v); };
  auto add_pointer = [&](uint64_t p) {
    // An end pointer belongs to the allocation it ends; what is in no allocation stands for itself.
    Range a = rt::arena_range(p);
    if (!a.size()) a = rt::arena_range(p - 1);
    const uintptr_t base = a.size() ? a.lo : p;
    auto it = std::find(bases->begin(), bases->end(), base);
    add(uint64_t(it - bases->begin()));
    if (it == bases->end()) {
      bases->push_back(base);
      add(a.size());
    }
    add(p - base);
  };
  auto add_plan = [&](const jit::LaunchPlan& plan, const GwLaunch& launch) {
    add(plan.kernel ? plan.kernel->content_hash() : hash_bytes(plan.info->name.data(), plan.info->name.size()));
    for (int a = 0; a < 3; a++) {
      add(launch.grid[a]);
      add(launch.block[a]);
    }
    add(launch.shared_bytes);
  };
  auto add_slots = [&](const KernelInfo& info, const uint64_t* v) {
    for (size_t s = 0; s < info.slots.size(); s++) {
      if (info.slots[s].kind == ParamKind::Pointer) add_pointer(v[s]);
      else add(v[s]);
    }
  };
  for (Id i : set) {
    const rt::Op& op = *nodes[i].op;
    add(uint64_t(op.kind));
    add(op.contract);
    switch (op.kind) {
      case OpKind::Launch:
        add_plan(*op.launch.plan, op.launch.launch);
        add_slots(*op.launch.plan->info, nodes[i].slots);
        break;
      case OpKind::LaunchLoop: {
        const rt::LaunchLoop& loop = *op.loop;
        add(loop.period);
        add(loop.iters);
        add(loop.reps);
        std::vector<uint64_t> v;
        LoopLaunch l;
        for (uint32_t k = 0; k < loop.period; k++) {
          const jit::LaunchPlan& plan = *loop.body[k].plan;
          // Two iterations describe the motion; the stride of a parameter word that belongs to no slot does not matter.
          for (uint64_t it : {uint64_t(0), std::min<uint64_t>(1, loop.iters - 1)}) {
            l.set(loop, it, k);
            v.resize(plan.info->slots.size());
            load_slots(*plan.info, l.params, plan.globals, v.data());
            if (it == 0) add_plan(plan, l.op.launch);
            add_slots(*plan.info, v.data());
          }
        }
        break;
      }
      case OpKind::Copy:
      case OpKind::Copy2D:
        add_pointer(uintptr_t(op.copy.dst));
        add_pointer(uintptr_t(op.copy.src));
        add(op.copy.bytes);
        add(op.copy.dpitch);
        add(op.copy.spitch);
        add(op.copy.height);
        break;
      case OpKind::Set:
        add_pointer(uintptr_t(op.set.dst));
        add(op.set.value);
        add(op.set.value_bytes);
        add(op.set.count);
        break;
      case OpKind::Free:
      case OpKind::Unregister: add_pointer(uintptr_t(op.free.p)); break;
      case OpKind::Native:
        add(uint64_t(uintptr_t(op.native.fn)));
        for (uint32_t s = 0; s < op.native.nspans; s++) {
          add_pointer(uintptr_t(op.native.spans[s].p));
          add(op.native.spans[s].bytes);
          add(op.native.spans[s].mode);
        }
        break;
      default: break;
    }
  }
  return h;
}

// ---- rewriting ------------------------------------------------------------------------------------------------------------

// A walk over the graph in which every group is one node. The set becomes one more group; it closes a cycle iff a path that leaves it comes back.
bool PendingGraph::Impl::stays_acyclic(std::span<const Id> set) const {
  std::vector<uint8_t> inside(nodes.size(), 0), seen(nodes.size(), 0);
  std::vector<Id> stack;
  for (Id i : set) inside[i] = 1;
  bool closed = false;
  auto visit = [&](Id i) {
    if (inside[i]) closed = true;
    else if (!seen[i]) {
      seen[i] = 1;
      stack.push_back(i);
    }
  };
  for (Id i : set) {
    for (uint32_t e = succ_begin[i]; e < succ_begin[i + 1]; e++) if (!inside[succ_list[e]]) visit(succ_list[e]);
  }
  while (!stack.empty() && !closed) {
    const Id i = stack.back();
    stack.pop_back();
    for (uint32_t e = succ_begin[i]; e < succ_begin[i + 1]; e++) visit(succ_list[e]);
    if (items[i]->group != kNone) for (Id m : groups[items[i]->group]->nodes) visit(m);
  }
  return !closed;
}

gwResult PendingGraph::Impl::replace(std::span<const Id> set, std::unique_ptr<Action> a) {
  if (!a || !sorted_and_valid(set, uint32_t(nodes.size()))) return refuse(GW_ERROR_INVALID_VALUE, "replace: the node list is empty, unsorted or out of range");
  ActionInfo info = a->info();
  uint32_t allowed = ~0u;
  double displaced = 0;
  bool cost_known = true;
  std::vector<uint32_t> covered;     // groups that would be displaced
  for (Id i : set) {
    const Node& n = nodes[i];
    if (n.fence) return refuse(GW_ERROR_INVALID_VALUE, "replace: node " + std::to_string(i) + " is a fence");
    if (n.state == State::Dead) return refuse(GW_ERROR_INVALID_VALUE, "replace: node " + std::to_string(i) + " is dead");
    if (n.op->kind == OpKind::Launch || n.op->kind == OpKind::LaunchLoop) allowed &= n.op->contract;
    // The pass that made use of expand() wants the other iterations as well. The executor plans them when it gets there.
    if (n.op->kind == OpKind::LaunchLoop && items[i]->expansion != kNone) return refuse(GW_ERROR_NOT_PERMITTED, "replace: the rest of an expanded loop is planned later");
    if (n.state == State::Replaced) {
      covered.push_back(items[i]->group);
      continue;
    }
    displaced += items[i]->plain_ns;
    const bool work = n.op->kind != OpKind::Free && n.op->kind != OpKind::Unregister && n.op->kind != OpKind::EventRecord && n.op->kind != OpKind::EventWait;
    cost_known &= items[i]->plain_ns > 0 || !work;
  }
  if (info.used_contract & ~allowed) return refuse(GW_ERROR_INVALID_VALUE, "replace: the action uses relaxations that a launch does not permit");
  std::sort(covered.begin(), covered.end());
  covered.erase(std::unique(covered.begin(), covered.end()), covered.end());
  for (uint32_t g : covered) {
    for (Id i : groups[g]->nodes) {
      if (!std::binary_search(set.begin(), set.end(), i)) return refuse(GW_ERROR_INVALID_VALUE, "replace: covers another action only in part");
    }
    displaced += groups[g]->info.est_ns;
    cost_known &= groups[g]->info.est_ns > 0;
  }
  if (!stays_acyclic(set)) return refuse(GW_ERROR_INVALID_VALUE, "replace: a dependence leaves the set and comes back");
  if (cost_known && info.est_ns >= displaced) return refuse(GW_ERROR_NOT_PERMITTED, "replace: not expected to be faster than what it replaces");

  for (uint32_t g : covered) {
    groups[g]->nodes.clear();
    groups[g]->action.reset();
  }
  auto group = std::make_unique<Group>();
  group->nodes.assign(set.begin(), set.end());
  group->action = std::move(a);
  group->info = std::move(info);
  for (Id i : set) {
    nodes[i].state = State::Replaced;
    items[i]->group = uint32_t(groups.size());
    group->plain_ns += items[i]->plain_ns;
  }
  groups.push_back(std::move(group));
  return GW_OK;
}

// One sweep from the end of the window to its start, keeping the set of bytes that nobody will look at any more.
gwResult PendingGraph::Impl::kill(std::span<const Id> set, const char* pass) {
  if (!sorted_and_valid(set, uint32_t(nodes.size()))) return refuse(GW_ERROR_INVALID_VALUE, "kill: the node list is empty, unsorted or out of range");
  RangeSet unread;
  size_t left = set.size();
  for (Id j = uint32_t(nodes.size()); j-- > set.front();) {
    const Node& n = nodes[j];
    if (n.state == State::Dead) continue;
    if (left && set[left - 1] == j) {
      left--;
      const std::string who = "kill: node " + std::to_string(j);
      if (n.state != State::Pending || n.fence) return refuse(GW_ERROR_INVALID_VALUE, who + " is not pending");
      const bool erasable = n.op->kind == OpKind::Launch || n.op->kind == OpKind::LaunchLoop || n.op->kind == OpKind::Copy || n.op->kind == OpKind::Copy2D ||
                            n.op->kind == OpKind::Set;
      if (!erasable) return refuse(GW_ERROR_INVALID_VALUE, who + " is not a launch, copy or fill");
      if (has_host_effects(*n.op)) return refuse(GW_ERROR_INVALID_VALUE, who + " has host-visible effects");
      if (!n.fp->known) return refuse(GW_ERROR_INVALID_VALUE, who + " may write anywhere");
      for (const Range& w : n.fp->writes) {
        if (!unread.contains(w) || host_may_watch(w)) return refuse(GW_ERROR_INVALID_VALUE, who + " writes bytes that may be read later");
      }
      continue;                      // it does not run: its reads and writes do not happen
    }
    if (!n.fp->known) {
      unread.clear();
      continue;
    }
    add_overwritten(*n.op, *n.fp, &unread);
    if (n.op->kind == OpKind::Free) for (const Range& w : n.fp->writes) unread.add(w);
    for (const Range& r : n.fp->reads) unread.remove(r);
  }
  for (Id i : set) {
    nodes[i].state = State::Dead;
    items[i]->killed_by = pass;
  }
  link();                            // dead operations order nothing
  log(2, "%s: %zu operation(s) dropped, nobody reads what they write", pass, set.size());
  return GW_OK;
}

gwResult PendingGraph::Impl::expand(Id loop_id, uint64_t max_launches) {
  if (loop_id >= nodes.size() || nodes[loop_id].op->kind != OpKind::LaunchLoop) return refuse(GW_ERROR_INVALID_VALUE, "expand: not a launch loop");
  if (nodes[loop_id].state != State::Pending || nodes[loop_id].fence) return refuse(GW_ERROR_INVALID_VALUE, "expand: the loop is a fence or covered already");
  const rt::Op& op = *nodes[loop_id].op;
  const rt::LaunchLoop& loop = *op.loop;
  const uint64_t seq = items[loop_id]->seq;

  // Whole iterations only. If they all fit once, whole repetitions only.
  const uint64_t fit = max_launches / loop.period;
  const uint64_t reps = fit >= loop.iters ? std::min(loop.reps, fit / loop.iters) : 1;
  const uint64_t iters = std::min(loop.iters, fit);
  if (!fit || !loop.iters || !loop.reps) return refuse(GW_ERROR_NOT_PERMITTED, "expand: not one iteration fits into the limit");

  expansions.emplace_back();
  Expansion& x = expansions.back();
  const uint32_t index = uint32_t(expansions.size()) - 1;
  x.loop = &op;
  x.parent = items[loop_id]->expansion;
  auto new_op = [&](OpKind kind) -> rt::Op& {
    x.ops.emplace_back();
    rt::Op& o = x.ops.back();
    o.kind = kind;
    o.contract = op.contract;
    o.stream = op.stream;
    o.epoch = op.epoch;
    o.seq = op.seq;
    o.submit_ns = op.submit_ns;
    return o;
  };
  for (uint64_t r = 0; r < reps; r++) {
    for (uint64_t i = 0; i < iters; i++) {
      for (uint32_t k = 0; k < loop.period; k++) {
        x.launches.emplace_back();
        x.launches.back().set(loop, i, k);
        new_op(OpKind::Launch).launch = x.launches.back().op;
      }
    }
  }
  auto add_rest = [&](uint64_t first_iter, uint64_t n, uint64_t times) {
    if (!n || !times) return;
    x.rest.emplace_back(loop);
    rt::LaunchLoop& l = x.rest.back();
    for (uint32_t k = 0; k < l.period; k++) for (uint32_t w = 0; w < l.body[k].nwords; w++) l.body[k].first[w] += first_iter * uint64_t(l.body[k].stride[w]);
    l.iters = n;
    l.reps = times;
    new_op(OpKind::LaunchLoop).loop = &l;
  };
  add_rest(iters, loop.iters - iters, 1);     // what is left of the first repetition
  add_rest(0, loop.iters, loop.reps - reps);  // and the other repetitions

  // Rebuild. Footprints of the other nodes stay as they are; groups keep their nodes under new numbers.
  std::vector<Node> old_nodes = std::move(nodes);
  std::vector<std::unique_ptr<Item>> old_items = std::move(items);
  nodes.clear();
  items.clear();
  std::vector<Id> new_id(old_nodes.size());
  for (Id i = 0; i < old_nodes.size(); i++) {
    new_id[i] = uint32_t(nodes.size());
    if (i != loop_id) {
      nodes.push_back(old_nodes[i]);
      items.push_back(std::move(old_items[i]));
      continue;
    }
    for (const rt::Op& o : x.ops) {
      // Constants are safe: a loop that writes its own is a fence, and one whose constants have a pending write never gets into a window.
      GW_CHECK_INTERNAL(add(o, seq));
      items.back()->expansion = index;
    }
    spare.push_back(std::move(old_items[i]));
  }
  for (auto& g : groups) for (Id& i : g->nodes) i = new_id[i];
  link();
  return GW_OK;
}

void PendingGraph::Impl::undo_unused_expansions() {
  if (expansions.empty()) return;
  std::vector<uint8_t> used(expansions.size(), 0);
  for (Id i = 0; i < nodes.size(); i++) {
    if (nodes[i].state == State::Pending) continue;
    // The rest of a loop may have been expanded in turn: then the loop it came from cannot be put back either.
    for (uint32_t e = items[i]->expansion; e != kNone; e = expansions[e].parent) used[e] = 1;
  }
  if (std::all_of(used.begin(), used.end(), [](uint8_t u) { return u; })) return;
  auto outermost_unused = [&](uint32_t e) {
    while (expansions[e].parent != kNone && !used[expansions[e].parent]) e = expansions[e].parent;
    return e;
  };

  std::vector<Node> old_nodes = std::move(nodes);
  std::vector<std::unique_ptr<Item>> old_items = std::move(items);
  nodes.clear();
  items.clear();
  std::vector<Id> new_id(old_nodes.size());
  uint32_t undone = kNone;           // the expansion whose loop has just been put back
  for (Id i = 0; i < old_nodes.size(); i++) {
    uint32_t e = old_items[i]->expansion;
    if (e == kNone || used[e]) {
      new_id[i] = uint32_t(nodes.size());
      nodes.push_back(old_nodes[i]);
      items.push_back(std::move(old_items[i]));
      continue;
    }
    e = outermost_unused(e);
    if (e != undone) {
      undone = e;
      GW_CHECK_INTERNAL(add(*expansions[e].loop, old_items[i]->seq));
      items.back()->expansion = expansions[e].parent;
    }
    new_id[i] = uint32_t(nodes.size()) - 1;
    spare.push_back(std::move(old_items[i]));
  }
  for (auto& g : groups) for (Id& i : g->nodes) i = new_id[i];
  link();
}

// ---- the public face ------------------------------------------------------------------------------------------------------

PendingGraph::PendingGraph(std::unique_ptr<Impl> i) : p_(std::move(i)) {}
PendingGraph::~PendingGraph() = default;

uint32_t PendingGraph::size() const { return uint32_t(p_->nodes.size()); }
const PendingGraph::Node& PendingGraph::node(Id i) const { return p_->nodes[i]; }
std::span<const PendingGraph::Id> PendingGraph::preds(Id i) const {
  return {p_->pred_list.data() + p_->pred_begin[i], p_->pred_begin[i + 1] - p_->pred_begin[i]};
}
bool PendingGraph::reaches(Id from, Id to) const { return from < size() && to < size() && p_->path(from, to); }

uint32_t PendingGraph::contract(std::span<const Id> nodes) const {
  uint32_t c = GW_CONTRACT_ALL;
  bool any = false;
  for (Id i : nodes) {
    const OpKind k = p_->nodes[i].op->kind;
    if (k != OpKind::Launch && k != OpKind::LaunchLoop) continue;  // copies and frees compute nothing
    c &= p_->nodes[i].op->contract;
    any = true;
  }
  return any ? c : 0;
}

bool PendingGraph::live_after(Range r, Id i) const {
  if (!r.size()) return false;
  return host_may_watch(r) || !p_->live_parts(r, i).empty();
}

PendingGraph::History PendingGraph::history(std::span<const Id> set) const {
  const History h = Knowledge::get().history(p_->signature(set, nullptr));
  if (h.runs) return h;
  // Never replaced as a whole. If all of them have run one by one, the sum is what they took.
  History sum{~uint64_t(0), 0};
  for (Id i : set) {
    const rt::Op& op = *p_->nodes[i].op;
    if (op.kind != OpKind::Launch) continue;
    const History x = Knowledge::get().plain_history(*op.launch.plan);
    if (!x.runs) return {0, 0};
    sum.runs = std::min(sum.runs, x.runs);
    sum.mean_ns += x.mean_ns;
  }
  return sum.runs == ~uint64_t(0) ? History{0, 0} : sum;
}

uint64_t PendingGraph::signature(std::span<const Id> set) const { return p_->signature(set, nullptr); }
std::vector<uintptr_t> PendingGraph::pointer_binding(std::span<const Id> set) const {
  std::vector<uintptr_t> bases;
  p_->signature(set, &bases);
  return bases;
}
std::shared_ptr<const void> PendingGraph::recipe(const char* pass, uint64_t signature) const { return Knowledge::get().recipe(pass, signature); }
void PendingGraph::store_recipe(const char* pass, uint64_t signature, std::shared_ptr<const void> r) {
  Knowledge::get().store_recipe(pass, signature, std::move(r));
}
gwResult PendingGraph::replace(std::span<const Id> set, std::unique_ptr<Action> a) { return p_->replace(set, std::move(a)); }
const ActionInfo* PendingGraph::covered_by(Id i) const {
  const uint32_t g = p_->items[i]->group;
  return g == Impl::kNone ? nullptr : &p_->groups[g]->info;
}
std::span<const PendingGraph::Id> PendingGraph::group(Id i) const {
  const uint32_t g = p_->items[i]->group;
  return g == Impl::kNone ? std::span<const Id>{} : std::span<const Id>(p_->groups[g]->nodes);
}
gwResult PendingGraph::expand(Id loop, uint64_t max_launches) { return p_->expand(loop, max_launches); }
gwResult PendingGraph::kill(std::span<const Id> set, const char* pass) { return p_->kill(set, pass); }

}  // namespace gw::planner
