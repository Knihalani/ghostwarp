// Registered memory: pinned host arrays and module variables in host storage. There are few of them, and they rarely change: a sorted list behind a lock.
#include <algorithm>
#include <mutex>
#include <vector>

#include "runtime/arena_internal.h"
#include "runtime/ledger_internal.h"

namespace gw::rt {
namespace {

struct Registration {
  AllocInfo info;                    // the union
  struct Base { uintptr_t p; bool leaving; };
  std::vector<Base> bases;           // one entry per call of arena_register. leaving: its removal is on its way through the log
};
struct Registry {
  std::mutex mu;
  std::vector<Registration> list;    // by address, disjoint
  std::atomic<uint32_t> count{0};    // lets lookups skip the lock while nothing is registered
  std::atomic<uint64_t> host{0}, managed{0};

  // The registration containing p, or null.
  Registration* locate(uintptr_t p) {
    auto it = std::upper_bound(list.begin(), list.end(), p, [](uintptr_t a, const Registration& r) { return a < r.info.range.lo; });
    if (it == list.begin()) return nullptr;
    --it;
    return p < it->info.range.hi ? &*it : nullptr;
  }
  void changed() {
    count.store(uint32_t(list.size()), std::memory_order_release);
    const auto with = [&](uint32_t flag) { return uint64_t(std::count_if(list.begin(), list.end(), [&](const Registration& r) { return (r.info.flags & flag) != 0; })); };
    host.store(with(GW_MEM_HOST), std::memory_order_relaxed);
    managed.store(with(GW_MEM_MANAGED), std::memory_order_relaxed);
  }
  Registration::Base* find_base(uintptr_t p, bool leaving) {
    Registration* r = locate(p);
    if (!r) return nullptr;
    auto b = std::find_if(r->bases.begin(), r->bases.end(), [&](const Registration::Base& x) { return x.p == p && x.leaving == leaving; });
    return b == r->bases.end() ? nullptr : &*b;
  }
  bool remove(uintptr_t p) {
    Registration::Base* b = find_base(p, true);
    if (!b) b = find_base(p, false);
    if (!b) return false;
    Registration* r = locate(p);
    r->bases.erase(r->bases.begin() + (b - r->bases.data()));
    if (r->bases.empty()) {
      ledger_abandon(r->info.id);
      list.erase(list.begin() + (r - list.data()));
    }
    changed();
    return true;
  }
};
Registry& registry() { static Registry* r = new Registry; return *r; }

gwResult not_registered() {
  set_error_detail("this address was not registered");
  return GW_ERROR_INVALID_VALUE;
}

}  // namespace

bool registry_find(uintptr_t p, AllocInfo* out) {
  Registry& s = registry();
  if (!s.count.load(std::memory_order_acquire)) return false;
  std::lock_guard lock(s.mu);
  const Registration* r = s.locate(p);
  if (r) *out = r->info;
  return r != nullptr;
}
uint32_t registry_fetch_mark(uintptr_t p, uint32_t flags) {
  Registry& s = registry();
  std::lock_guard lock(s.mu);
  Registration* r = s.locate(p);
  if (!r) return ~0u;
  const uint32_t before = r->info.flags;
  r->info.flags |= flags;
  return before;
}
uint64_t registry_host_allocations() { return registry().host.load(std::memory_order_relaxed); }
uint64_t registry_managed_allocations() { return registry().managed.load(std::memory_order_relaxed); }

gwResult arena_register(void* p, size_t bytes, uint32_t flags) {
  Registration merged{{{uintptr_t(p), uintptr_t(p) + bytes}, flags, 0}, {{uintptr_t(p), false}}};
  Range& range = merged.info.range;
  if (!p || !bytes || range.hi < range.lo) {
    set_error_detail("empty or wrapping address range");
    return GW_ERROR_INVALID_VALUE;
  }
  if (range.overlaps(arena_window())) {
    set_error_detail("the range belongs to ghostwarp already: gwMemAlloc returned it");
    return GW_ERROR_INVALID_VALUE;
  }
  Registry& s = registry();
  std::lock_guard lock(s.mu);
  // Everything the new range overlaps becomes one allocation with it.
  auto first = std::find_if(s.list.begin(), s.list.end(), [&](const Registration& r) { return r.info.range.hi > uintptr_t(p); });
  auto last = first;
  for (; last != s.list.end() && last->info.range.overlaps(range); ++last) {
    if ((last->info.flags & ~kEscaped) != merged.info.flags) {
      set_error_detail("the range overlaps memory that is registered as another kind");
      return GW_ERROR_INVALID_VALUE;
    }
  }
  if (last - first == 1 && first->info.range.contains(range)) {  // nothing changes, so what is known about the memory stays true
    first->bases.push_back(merged.bases[0]);
    return GW_OK;
  }
  for (auto it = first; it != last; ++it) {
    range = {std::min(range.lo, it->info.range.lo), std::max(range.hi, it->info.range.hi)};
    merged.info.flags |= it->info.flags;
    merged.bases.insert(merged.bases.end(), it->bases.begin(), it->bases.end());
    ledger_abandon(it->info.id);
  }
  merged.info.id = new_stamp();
  first = s.list.erase(first, last);
  s.list.insert(first, std::move(merged));
  s.changed();
  return GW_OK;
}

// Also what executors call for OpKind::Unregister, so a registration that is on its way out goes first.
gwResult arena_unregister(void* p) {
  Registry& s = registry();
  std::lock_guard lock(s.mu);
  return s.remove(uintptr_t(p)) ? GW_OK : not_registered();
}
gwResult registry_begin_unregister(void* p) {
  Registry& s = registry();
  std::lock_guard lock(s.mu);
  Registration::Base* b = s.find_base(uintptr_t(p), false);
  if (!b) return not_registered();
  b->leaving = true;
  return GW_OK;
}

}  // namespace gw::rt
