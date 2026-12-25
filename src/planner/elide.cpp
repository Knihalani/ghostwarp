// elide.cpp - work that need not be done at all.
#include <algorithm>

#include "planner/passes.h"
#include "planner/ranges.h"
#include "planner/window.h"

namespace gw::planner {
namespace {

using Id = PendingGraph::Id;
using rt::OpKind;

// Dead stores on the scale of launches. One sweep from the end of the window, with the set of bytes that nobody reads any more: freed, or overwritten
// before the next read. What writes only such bytes goes, and then its own reads do not count either.
class Elide final : public Pass {
 public:
  const char* name() const override { return "elide"; }
  int order() const override { return kOrderElide; }

  bool run(PendingGraph& g) override {
    // Without a second operation nothing can overwrite or free anything.
    if (g.size() < 2) return false;
    RangeSet unread;
    std::vector<Id> dead;
    for (Id i = g.size(); i-- > 0;) {
      const PendingGraph::Node& n = g.node(i);
      if (n.state == PendingGraph::State::Dead) continue;
      if (is_dead(n, unread)) {
        dead.push_back(i);
        continue;
      }
      if (!n.fp->known) {
        unread.clear();
        continue;
      }
      add_overwritten(*n.op, *n.fp, &unread);
      if (n.op->kind == OpKind::Free) for (const Range& w : n.fp->writes) unread.add(w);
      for (const Range& r : n.fp->reads) unread.remove(r);
    }
    if (dead.empty()) return false;
    std::reverse(dead.begin(), dead.end());
    return g.kill(dead, name()) == GW_OK;
  }

 private:
  static bool is_dead(const PendingGraph::Node& n, const RangeSet& unread) {
    const OpKind k = n.op->kind;
    if (k != OpKind::Launch && k != OpKind::LaunchLoop && k != OpKind::Copy && k != OpKind::Copy2D && k != OpKind::Set) return false;
    if (n.fence || n.state != PendingGraph::State::Pending || !n.fp->known || has_host_effects(*n.op)) return false;
    return std::all_of(n.fp->writes.begin(), n.fp->writes.end(), [&](const Range& w) { return unread.contains(w) && !host_may_watch(w); });
  }
};

// Stands for a launch that has just been executed with the same arguments on the same data.
class Repeated final : public Action {
 public:
  explicit Repeated(uint64_t threads) { info_.threads = info_.threads_skipped = threads; }
  ActionInfo info() const override { return info_; }
  rt::Fault run(ExecEnv&) override { return rt::kNoFault; }

 private:
  ActionInfo info_{"elide-repeats", "none", "repeats an earlier launch"};
};

// Launch j does nothing new if an earlier launch i of the window had the same kernel, shape and arguments, and between the two nobody wrote what they read or
// write. Nor may the launch read its own output: `x += 1` twice is not `x += 1`.
class ElideRepeats final : public Pass {
 public:
  const char* name() const override { return "elide-repeats"; }
  int order() const override { return kOrderElide + 10; }
  bool default_on() const override { return false; }
  uint32_t min_launches() const override { return 2; }

  bool run(PendingGraph& g) override {
    struct Seen { Id id; uint64_t signature; std::vector<uintptr_t> bases; };
    std::vector<Seen> seen;          // launches whose effect is still in memory, untouched
    bool changed = false;
    for (Id j = 0; j < g.size(); j++) {
      const PendingGraph::Node& n = g.node(j);
      if (n.state == PendingGraph::State::Dead) continue;
      if (!n.fp->known) {
        seen.clear();
        continue;
      }
      const Id one[1] = {j};
      const bool candidate = n.op->kind == OpKind::Launch && n.state == PendingGraph::State::Pending && n.fp->order_free && !has_host_effects(*n.op) && !overlap(n.fp->reads, n.fp->writes);
      const uint64_t signature = candidate ? g.signature(one) : 0;
      std::vector<uintptr_t> bases = candidate ? g.pointer_binding(one) : std::vector<uintptr_t>{};
      const bool repeat = candidate && std::any_of(seen.begin(), seen.end(), [&](const Seen& s) { return s.signature == signature && s.bases == bases; });
      if (repeat && g.replace(one, std::make_unique<Repeated>(n.op->launch.launch.nblocks * n.op->launch.launch.threads_per_block)) == GW_OK) {
        changed = true;
        continue;                    // writes nothing, so the others stay valid
      }
      std::erase_if(seen, [&](const Seen& s) { return overlap(g.node(s.id).fp->reads, n.fp->writes) || overlap(g.node(s.id).fp->writes, n.fp->writes); });
      if (candidate) seen.push_back({j, signature, std::move(bases)});
      if (seen.size() > kRemembered) seen.erase(seen.begin());
    }
    return changed;
  }

 private:
  static constexpr size_t kRemembered = 64;
  static bool overlap(const std::vector<Range>& a, const std::vector<Range>& b) {
    for (const Range& x : a) for (const Range& y : b) if (x.overlaps(y)) return true;
    return false;
  }
};

}  // namespace

std::unique_ptr<Pass> make_elide_pass() { return std::make_unique<Elide>(); }
std::unique_ptr<Pass> make_elide_repeats_pass() { return std::make_unique<ElideRepeats>(); }

}  // namespace gw::planner
