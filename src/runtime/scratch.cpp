// ScratchLease: temporary memory for one operation, kept mapped between operations.
#include <sys/mman.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "base/env.h"
#include "runtime/arena_internal.h"

namespace gw::rt {
namespace {

constexpr size_t kPage = 4096, kHugePage = 2u << 20, kCacheLimit = 1u << 30;
constexpr size_t round_up(size_t n, size_t to) { return (n + to - 1) / to * to; }

// [base, base + bytes) is usable and followed by an unmapped page.
struct Mapping { char* base; size_t bytes; };

struct Pool {
  std::mutex mu;
  std::multimap<size_t, char*> cached;               // by size
  std::unordered_map<const void*, Mapping> leased;   // by the address the user has
  size_t cached_bytes = 0;
  uint32_t colour = 0;
};
Pool& pool() { static Pool* p = new Pool; return *p; }

Mapping map(size_t bytes) {
  const size_t slack = bytes >= kHugePage ? kHugePage : 0, total = bytes + slack + kPage;
  auto* p = static_cast<char*>(mmap(nullptr, total, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (p == MAP_FAILED) return {nullptr, 0};
  char* base = slack ? reinterpret_cast<char*>(round_up(uintptr_t(p), kHugePage)) : p;
  if (base > p) munmap(p, size_t(base - p));
  char* const guard = base + bytes;
  if (p + total > guard + kPage) munmap(guard + kPage, size_t(p + total - guard - kPage));
  if (mprotect(base, bytes, PROT_READ | PROT_WRITE) != 0) {
    munmap(base, bytes + kPage);
    return {nullptr, 0};
  }
  if (slack) madvise(base, bytes, MADV_HUGEPAGE);
  return {base, bytes};
}

}  // namespace

ScratchLease::ScratchLease(size_t bytes) {
  if (!bytes) return;
  Pool& s = pool();
  uint32_t seq;
  Mapping m{nullptr, 0};
  const size_t need = round_up(bytes + 8 * 1536, bytes >= kHugePage / 2 ? kHugePage : 64u << 10);
  {
    std::lock_guard lock(s.mu);
    seq = s.colour++;
    if (auto it = s.cached.lower_bound(need); it != s.cached.end() && it->first <= 2 * need) {
      m = {it->second, it->first};
      s.cached_bytes -= it->first;
      s.cached.erase(it);
    }
  }
  if (!m.base) {
    if (!charge_memory(need) && !(trim_scratch() && charge_memory(need))) return;
    m = map(need);
    if (!m.base) {
      discharge_memory(need);
      return;
    }
  }
  // Different offsets modulo 4 KB for leases that are used together. With guards the end counts instead.
  p_ = config().guard ? m.base + ((m.bytes - bytes) & ~size_t(63)) : m.base + (seq % 8) * 1536;
  n_ = bytes;
  std::lock_guard lock(s.mu);
  s.leased[p_] = m;
}
ScratchLease::ScratchLease(ScratchLease&& o) noexcept : p_(std::exchange(o.p_, nullptr)), n_(std::exchange(o.n_, 0)) {}
ScratchLease& ScratchLease::operator=(ScratchLease&& o) noexcept {
  std::swap(p_, o.p_);
  std::swap(n_, o.n_);
  return *this;
}
ScratchLease::~ScratchLease() {
  if (!p_) return;
  Pool& s = pool();
  Mapping m;
  {
    std::lock_guard lock(s.mu);
    auto it = s.leased.find(p_);
    m = it->second;
    s.leased.erase(it);
    if (s.cached_bytes + m.bytes <= kCacheLimit) {
      s.cached.emplace(m.bytes, m.base);
      s.cached_bytes += m.bytes;
      return;
    }
  }
  munmap(m.base, m.bytes + kPage);
  discharge_memory(m.bytes);
}

size_t trim_scratch() {
  Pool& s = pool();
  std::multimap<size_t, char*> dropped;
  {
    std::lock_guard lock(s.mu);
    dropped.swap(s.cached);
    s.cached_bytes = 0;
  }
  size_t bytes = 0;
  for (auto [n, base] : dropped) {
    munmap(base, n + kPage);
    bytes += n;
  }
  if (bytes) discharge_memory(bytes);
  return bytes;
}

}  // namespace gw::rt
