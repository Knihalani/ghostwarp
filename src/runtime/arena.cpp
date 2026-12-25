// Functional stub over malloc: a list of allocations behind a mutex. Prototype: scratchpad runtime/gw_arena.h.
#include "runtime/arena.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace gw::rt {
namespace {

struct Allocation {
  AllocInfo info;
  std::vector<uintptr_t> registered;  // bases handed to arena_register, one entry per call; empty for memory of our own
};
struct State {
  std::mutex mu;
  std::map<uintptr_t, Allocation> by_base;
  uint64_t next_id = 1, live = 0, peak = 0;
};
State& state() { static State* s = new State; return *s; }

constexpr size_t kGap = 256;
void* raw_alloc(size_t bytes) { return std::aligned_alloc(512, (bytes + kGap + 511) & ~size_t(511)); }

// The allocation containing p, or end().
std::map<uintptr_t, Allocation>::iterator locate(State& s, uintptr_t p) {
  auto it = s.by_base.upper_bound(p);
  if (it == s.by_base.begin()) return s.by_base.end();
  --it;
  return p < it->second.info.range.hi ? it : s.by_base.end();
}

}  // namespace

void* arena_alloc(size_t bytes, uint32_t flags) {
  if (!bytes) return nullptr;
  void* p = raw_alloc(bytes);
  if (!p) return nullptr;
  if (flags & GW_MEM_ZERO) std::memset(p, 0, bytes);
  State& s = state();
  std::lock_guard g(s.mu);
  const uintptr_t base = uintptr_t(p);
  s.by_base[base] = {{{base, base + bytes}, flags & ~uint32_t(GW_MEM_ZERO), s.next_id++}, {}};
  s.peak = std::max(s.peak, s.live += bytes);
  return p;
}
bool arena_free(void* p) {
  State& s = state();
  {
    std::lock_guard g(s.mu);
    auto it = s.by_base.find(uintptr_t(p));
    if (it == s.by_base.end() || !it->second.registered.empty()) return false;
    s.live -= it->second.info.range.size();
    s.by_base.erase(it);
  }
  std::free(p);
  return true;
}
bool arena_find(uintptr_t p, AllocInfo* out) {
  State& s = state();
  std::lock_guard g(s.mu);
  auto it = locate(s, p);
  if (it == s.by_base.end()) return false;
  *out = it->second.info;
  return true;
}
Range arena_range(uintptr_t p) { AllocInfo a; return arena_find(p, &a) ? a.range : Range{}; }
void arena_mark(uintptr_t p, uint32_t flags) {
  State& s = state();
  std::lock_guard g(s.mu);
  if (auto it = locate(s, p); it != s.by_base.end()) it->second.info.flags |= flags;
}

gwResult arena_register(void* p, size_t bytes, uint32_t flags) {
  if (!p || !bytes) return GW_ERROR_INVALID_VALUE;
  State& s = state();
  std::lock_guard g(s.mu);
  Allocation merged{{{uintptr_t(p), uintptr_t(p) + bytes}, flags, s.next_id}, {uintptr_t(p)}};
  std::vector<uintptr_t> absorbed;
  for (auto& [base, a] : s.by_base) {
    if (!a.info.range.overlaps(merged.info.range)) continue;
    if (a.registered.empty() || (a.info.flags & ~kEscaped) != flags) return GW_ERROR_INVALID_VALUE;
    absorbed.push_back(base);
    merged.registered.insert(merged.registered.end(), a.registered.begin(), a.registered.end());
  }
  for (uintptr_t base : absorbed) {
    const Range r = s.by_base[base].info.range;
    merged.info.range = {std::min(merged.info.range.lo, r.lo), std::max(merged.info.range.hi, r.hi)};
    s.by_base.erase(base);
  }
  s.next_id++;
  s.by_base[merged.info.range.lo] = std::move(merged);
  return GW_OK;
}
gwResult arena_unregister(void* p) {
  State& s = state();
  std::lock_guard g(s.mu);
  auto it = locate(s, uintptr_t(p));
  if (it == s.by_base.end()) return GW_ERROR_INVALID_VALUE;
  auto& bases = it->second.registered;
  auto one = std::find(bases.begin(), bases.end(), uintptr_t(p));
  if (one == bases.end()) return GW_ERROR_INVALID_VALUE;
  bases.erase(one);
  if (bases.empty()) s.by_base.erase(it);
  return GW_OK;
}
ArenaStats arena_stats() {
  State& s = state();
  std::lock_guard g(s.mu);
  const auto host = std::count_if(s.by_base.begin(), s.by_base.end(), [](const auto& e) { return (e.second.info.flags & GW_MEM_HOST) != 0; });
  return {s.live, 0, 0, s.peak, uint64_t(host)};
}

ScratchLease::ScratchLease(size_t bytes) : p_(bytes ? raw_alloc(bytes) : nullptr), n_(p_ ? bytes : 0) {}
ScratchLease::ScratchLease(ScratchLease&& o) noexcept : p_(std::exchange(o.p_, nullptr)), n_(std::exchange(o.n_, 0)) {}
ScratchLease& ScratchLease::operator=(ScratchLease&& o) noexcept { std::swap(p_, o.p_); std::swap(n_, o.n_); return *this; }
ScratchLease::~ScratchLease() { std::free(p_); }

}  // namespace gw::rt
