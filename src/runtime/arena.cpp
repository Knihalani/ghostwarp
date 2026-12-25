// Device memory: one reserved window of address space, cut into granules of 2 MB.
//
//   blocks up to 2 MB   from slabs: runs of granules cut into equal blocks. A slab stays what it is for the life of the process.
//   larger blocks       whole granules. Freed ones are merged with their neighbours, keep their pages, and are reused best fit.
//
// Colours. Two arrays whose addresses are equal modulo 4 KB make a 3-point stencil 6 to 9 times slower, because loads wait for stores to unrelated addresses. So
// neighbouring blocks of a slab differ modulo 4 KB, and large blocks start at offsets that change from one to the next.
#include "runtime/arena.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "base/env.h"
#include "base/status.h"
#include "runtime/arena_internal.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

constexpr size_t kPage = 4096, kGranule = 2u << 20, kGap = 256;
constexpr size_t kLargestBlock = 2u << 20;           // of a slab
constexpr uint8_t kPattern = 0xA5;                   // GW_GUARD=1
constexpr size_t round_up(size_t n, size_t to) { return (n + to - 1) / to * to; }

// One allocation as lock-free readers see it. The memory of these records is never reused for anything else, so a reader may look at one that is being freed. It
// notices by the id, which is 0 for a free record and never the same twice.
struct Record {
  std::atomic<uint64_t> id{0};
  std::atomic<uintptr_t> lo{0};
  std::atomic<size_t> bytes{0};
  std::atomic<uint32_t> flags{0};

  void set(uintptr_t p, size_t n, uint32_t f) {
    lo.store(p, std::memory_order_relaxed);
    bytes.store(n, std::memory_order_relaxed);
    flags.store(f, std::memory_order_relaxed);
    id.store(new_stamp(), std::memory_order_release);
  }
  bool read(uintptr_t p, AllocInfo* out) const {
    for (;;) {
      const uint64_t before = id.load(std::memory_order_acquire);
      if (!before) return false;
      const uintptr_t a = lo.load(std::memory_order_acquire);
      const size_t n = bytes.load(std::memory_order_acquire);
      const uint32_t f = flags.load(std::memory_order_acquire);
      if (id.load(std::memory_order_relaxed) != before) continue;
      if (p < a || p - a >= n) return false;
      *out = {{a, a + n}, f & ~kDying, before};
      return true;
    }
  }
};

// What a granule belongs to.
struct Span {
  uintptr_t lo = 0;                  // of the first block
  uint32_t stride = 0;               // slabs: distance of blocks. 0: a single allocation
  uint32_t granule = 0, granules = 0;
  Record* records = nullptr;         // one per block

  Record* record_of(uintptr_t p) const { return stride ? &records[(p - lo) / stride] : records; }
};

// Block sizes: 256, 512, 768, 1024, then four steps for every power of two.
constexpr size_t block_size(uint32_t c) {
  if (c < 4) return 256 * (c + 1);
  const uint32_t octave = (c - 4) / 4, step = (c - 4) % 4;
  return (size_t(1024) << octave) + (size_t(step + 1) << (octave + 8));
}
constexpr uint32_t class_of(size_t bytes) {
  if (bytes <= 1024) return uint32_t((bytes + 255) / 256) - 1;
  const uint32_t log = 63 - uint32_t(__builtin_clzll(bytes - 1));
  return 4 + (log - 10) * 4 + uint32_t(((bytes - 1) >> (log - 2)) & 3);
}
constexpr uint32_t kClasses = class_of(kLargestBlock) + 1;
static_assert(block_size(kClasses - 1) == kLargestBlock && block_size(class_of(1025)) == 1280 && block_size(class_of(1280)) == 1280);

constexpr size_t distance_4k(size_t n) { return std::min(n % kPage, kPage - n % kPage); }

// Room for the block and the gap behind it, such that any five consecutive blocks are at least 256 (from 2 KB on 512) bytes apart modulo 4 KB, and neighbours
// twice as far.
constexpr size_t block_stride(size_t size) {
  const size_t unit = size >= 2048 ? 512 : 256;
  auto good = [&](size_t s) { return distance_4k(s) >= 2 * unit && distance_4k(2 * s) >= unit && distance_4k(3 * s) >= unit && distance_4k(4 * s) >= unit; };
  size_t s = round_up(size + kGap, unit);
  while (!good(s)) s += unit;
  return s;
}

class Arena {
 public:
  static Arena& get() { static Arena* a = new Arena; return *a; }

  void* allocate(size_t bytes, uint32_t flags);
  bool release(void* p);
  bool charge(size_t bytes);
  void discharge(size_t bytes) { std::lock_guard lock(mu_); live_ -= bytes; }
  ArenaStats stats();

  bool find(uintptr_t p, AllocInfo* out) const {
    const Record* r = record(p);
    return r && r->read(p, out);
  }
  uint32_t fetch_mark(uintptr_t p, uint32_t flags) {
    AllocInfo a;
    return find(p, &a) ? record(p)->flags.fetch_or(flags, std::memory_order_acq_rel) : ~0u;
  }
  bool owns(uintptr_t p) const { return p - window_ < window_bytes_; }
  Range window() const { return {window_, window_ + window_bytes_}; }
  uint64_t host() const { return host_.load(std::memory_order_relaxed); }
  uint64_t managed() const { return managed_.load(std::memory_order_relaxed); }

 private:
  Arena();
  Record* record(uintptr_t p) const {
    if (!owns(p)) return nullptr;
    const Span* s = owners_[(p - window_) / kGranule].load(std::memory_order_acquire);
    return s && p >= s->lo ? s->record_of(p) : nullptr;
  }

  // All of these with mu_ held.
  bool charge_locked(size_t bytes);
  size_t trim_locked();
  bool take_granules(uint32_t n, uint32_t* first, bool* clean);
  void give_granules(uint32_t first, uint32_t n);
  Record* take_block(uint32_t c);
  Record* take_large(size_t bytes, uintptr_t* lo, bool* clean);
  Record* take_guarded(size_t bytes, uintptr_t* lo);
  void check_guard(const AllocInfo& a);
  uintptr_t address(uint32_t granule) const { return window_ + granule * kGranule; }

  uintptr_t window_ = 0;
  size_t window_bytes_ = 0;
  std::atomic<Span*>* owners_ = nullptr;  // one per granule. Fresh from mmap: the pages exist only where the window is in use
  const bool guard_ = config().guard;

  std::mutex mu_;
  uint32_t granules_ = 0, used_ = 0;      // size of the window; granules that were ever handed out
  std::map<uint32_t, uint32_t> free_;     // first granule -> count, below used_, merged
  std::vector<bool> resident_;            // free granules that still have pages
  uint64_t resident_free_ = 0;
  std::vector<Span*> spare_spans_;        // for large blocks
  struct Block { Record* record; uintptr_t lo; };
  std::vector<Block> free_blocks_[kClasses];
  uint32_t colour_ = 0;
  uint64_t limit_ = 0, live_ = 0, peak_ = 0;
  std::atomic<uint64_t> host_{0}, managed_{0};
};

Arena::Arena() {
  watch_for_fork();
  const uint64_t ram = uint64_t(sysconf(_SC_PHYS_PAGES)) * uint64_t(sysconf(_SC_PAGESIZE));
  limit_ = config().mem_limit ? config().mem_limit : ram / 4 * 3;
  // Address space costs nothing, but a process may have a limit on it: then take less.
  for (window_bytes_ = std::clamp<uint64_t>(std::max(limit_, ram) * 8, 256ull << 30, 16ull << 40); window_bytes_ >= (1ull << 30); window_bytes_ /= 2) {
    void* p = mmap(nullptr, window_bytes_ + kGranule, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) continue;
    window_ = round_up(uintptr_t(p), kGranule);
    break;
  }
  if (!window_) window_bytes_ = 0;        // every allocation will be refused
  granules_ = uint32_t(window_bytes_ / kGranule);
  void* table = mmap(nullptr, granules_ * sizeof(void*) + kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  GW_CHECK_INTERNAL(table != MAP_FAILED);
  owners_ = static_cast<std::atomic<Span*>*>(table);
}

bool Arena::charge_locked(size_t bytes) {
  if (bytes > limit_ || live_ > limit_ - bytes) return false;
  if (live_ + bytes + resident_free_ * kGranule > limit_) trim_locked();
  live_ += bytes;
  peak_ = std::max(peak_, live_);
  return true;
}
bool Arena::charge(size_t bytes) {
  {
    std::lock_guard lock(mu_);
    if (charge_locked(bytes)) return true;
  }
  return false;
}

// Gives the pages of free granules back to the system. The address space stays usable and reads as zero.
size_t Arena::trim_locked() {
  size_t bytes = 0;
  for (auto [first, count] : free_) {
    for (uint32_t g = first; g < first + count; g++) {
      if (!resident_[g]) continue;
      uint32_t n = 1;
      while (g + n < first + count && resident_[g + n]) n++;
      madvise(reinterpret_cast<void*>(address(g)), n * kGranule, MADV_DONTNEED);
      std::fill_n(resident_.begin() + g, n, false);
      bytes += n * kGranule;
      g += n;
    }
  }
  resident_free_ = 0;
  return bytes;
}

// clean: the memory reads as zero.
bool Arena::take_granules(uint32_t n, uint32_t* first, bool* clean) {
  auto best = free_.end();
  // With guards, freed address space stays unmapped as long as possible, so that late accesses fault.
  if (!guard_ || granules_ - used_ < std::max(n, granules_ / 2)) {
    for (auto it = free_.begin(); it != free_.end(); ++it) {
      if (it->second >= n && (best == free_.end() || it->second < best->second)) best = it;
    }
  }
  if (best != free_.end()) {
    *first = best->first;
    const uint32_t rest = best->second - n;
    free_.erase(best);
    if (rest) free_[*first + n] = rest;
    *clean = true;
    for (uint32_t g = *first; g < *first + n; g++) {
      if (!resident_[g]) continue;
      resident_[g] = false;
      resident_free_--;
      *clean = false;
    }
    return true;
  }
  if (granules_ - used_ < n) return false;
  if (!guard_) {
    void* p = reinterpret_cast<void*>(address(used_));
    if (mprotect(p, n * kGranule, PROT_READ | PROT_WRITE) != 0) return false;
    madvise(p, n * kGranule, MADV_HUGEPAGE);
  }
  *first = used_;
  *clean = true;
  used_ += n;
  resident_.resize(used_, false);
  return true;
}

void Arena::give_granules(uint32_t first, uint32_t n) {
  if (!guard_) {
    std::fill_n(resident_.begin() + first, n, true);
    resident_free_ += n;
  }
  auto next = free_.lower_bound(first);
  if (next != free_.end() && next->first == first + n) {
    n += next->second;
    next = free_.erase(next);
  }
  if (next != free_.begin()) {
    auto before = std::prev(next);
    if (before->first + before->second == first) {
      before->second += n;
      return;
    }
  }
  free_[first] = n;
}

Record* Arena::take_block(uint32_t c) {
  auto& blocks = free_blocks_[c];
  if (blocks.empty()) {
    const size_t stride = block_stride(block_size(c));
    const uint32_t granules = stride <= (128u << 10) + kPage ? 1 : 8;
    uint32_t first;
    bool clean;
    if (!take_granules(granules, &first, &clean)) return nullptr;
    const auto count = uint32_t(granules * kGranule / stride);
    auto* s = new Span{address(first), uint32_t(stride), first, granules, new Record[count + 1]};  // one more, always free, for addresses behind the last block
    for (uint32_t i = count; i-- > 0;) blocks.push_back({&s->records[i], s->lo + i * stride});
    for (uint32_t g = first; g < first + granules; g++) owners_[g].store(s, std::memory_order_release);
  }
  const Block b = blocks.back();
  blocks.pop_back();
  b.record->lo.store(b.lo, std::memory_order_relaxed);
  return b.record;
}

Record* Arena::take_large(size_t bytes, uintptr_t* lo, bool* clean) {
  const uint32_t seq = colour_++;
  size_t colour = (seq % 32) * (kPage + 1536);         // the page part spreads arrays over the sets of the L2 cache
  if (colour > bytes / 64) colour = (seq % 8) * 1536;  // 8 consecutive blocks are pairwise at least 512 bytes apart modulo 4 KB
  const auto n = uint32_t(round_up(colour + bytes + kGap, kGranule) / kGranule);
  uint32_t first;
  if (!take_granules(n, &first, clean)) return nullptr;
  Span* s = nullptr;
  if (spare_spans_.empty()) {
    s = new Span;
    s->records = new Record[1];
  } else {
    s = spare_spans_.back();
    spare_spans_.pop_back();
  }
  s->granule = first;
  s->granules = n;
  *lo = address(first) + colour;
  for (uint32_t g = first; g < first + n; g++) owners_[g].store(s, std::memory_order_release);
  return s->records;
}

// The allocation ends right before a page that is not mapped, except for up to 255 bytes that its alignment needs. Those are checked when it is freed.
Record* Arena::take_guarded(size_t bytes, uintptr_t* lo) {
  const auto n = uint32_t(round_up(bytes + kGap + 2 * kPage, kGranule) / kGranule);
  uint32_t first;
  bool clean;
  if (!take_granules(n, &first, &clean)) return nullptr;
  const uintptr_t end = address(first + n) - kPage;
  *lo = (end - bytes) & ~uintptr_t(kGap - 1);
  const uintptr_t from = *lo & ~uintptr_t(kPage - 1);
  if (mprotect(reinterpret_cast<void*>(from), end - from, PROT_READ | PROT_WRITE) != 0) {
    give_granules(first, n);
    return nullptr;
  }
  auto* s = new Span;                // records of guarded allocations are not reused either
  s->records = new Record[1];
  s->granule = first;
  s->granules = n;
  for (uint32_t g = first; g < first + n; g++) owners_[g].store(s, std::memory_order_release);
  return s->records;
}
void Arena::check_guard(const AllocInfo& a) {
  const uintptr_t end = round_up(a.range.hi, kPage);
  for (uintptr_t p = a.range.hi; p < end; p++) {
    if (*reinterpret_cast<const uint8_t*>(p) == kPattern) continue;
    log(1, "memory after the allocation [%#zx, %#zx) was overwritten at offset %+zd", size_t(a.range.lo), size_t(a.range.hi), ssize_t(p - a.range.lo));
    return;
  }
}

void* Arena::allocate(size_t bytes, uint32_t flags) {
  if (!bytes || bytes > window_bytes_) return nullptr;
  const bool zero = flags & GW_MEM_ZERO;
  uintptr_t lo = 0;
  bool clean = false;                // reads as zero already
  Record* r;
  {
    std::lock_guard lock(mu_);
    if (!charge_locked(bytes)) return nullptr;
    if (guard_) {
      r = take_guarded(bytes, &lo);
    } else if (bytes <= kLargestBlock) {
      r = take_block(class_of(bytes));
      if (r) lo = r->lo.load(std::memory_order_relaxed);
    } else {
      r = take_large(bytes, &lo, &clean);
    }
    if (!r) {
      live_ -= bytes;
      return nullptr;
    }
    if (flags & GW_MEM_HOST) host_++;
    if (flags & GW_MEM_MANAGED) managed_.fetch_add(1, std::memory_order_relaxed);
    r->set(lo, bytes, flags & ~uint32_t(GW_MEM_ZERO));
  }
  void* p = reinterpret_cast<void*>(lo);
  if (guard_) std::memset(p, kPattern, round_up(lo + bytes, kPage) - lo);
  if (zero && !clean) fill_bytes(p, 0, bytes);
  return p;
}

bool Arena::release(void* p) {
  std::lock_guard lock(mu_);
  AllocInfo a;
  if (!find(uintptr_t(p), &a) || a.range.lo != uintptr_t(p)) return false;
  Span* s = owners_[(a.range.lo - window_) / kGranule].load(std::memory_order_relaxed);
  Record* r = s->record_of(a.range.lo);
  if (guard_) check_guard(a);
  r->id.store(0, std::memory_order_release);
  live_ -= a.range.size();
  if (a.flags & GW_MEM_HOST) host_--;
  if (a.flags & GW_MEM_MANAGED) managed_.fetch_sub(1, std::memory_order_relaxed);
  if (s->stride) {
    free_blocks_[class_of(a.range.size())].push_back({r, a.range.lo});
    return true;
  }
  for (uint32_t g = s->granule; g < s->granule + s->granules; g++) owners_[g].store(nullptr, std::memory_order_release);
  if (guard_) {
    void* first = reinterpret_cast<void*>(address(s->granule));
    mprotect(first, s->granules * kGranule, PROT_NONE);
    madvise(first, s->granules * kGranule, MADV_DONTNEED);
  } else {
    spare_spans_.push_back(s);
  }
  give_granules(s->granule, s->granules);
  return true;
}

ArenaStats Arena::stats() {
  std::lock_guard lock(mu_);
  return {live_, resident_free_ * kGranule, limit_, peak_, arena_host_allocations()};
}

}  // namespace

void* arena_alloc(size_t bytes, uint32_t flags) {
  Arena& arena = Arena::get();
  if (void* p = arena.allocate(bytes, flags)) return p;
  if (!bytes || !trim_scratch()) return nullptr;
  return arena.allocate(bytes, flags);
}
bool arena_free(void* p) { return Arena::get().release(p); }
bool arena_find(uintptr_t p, AllocInfo* out) {
  const Arena& arena = Arena::get();
  return arena.owns(p) ? arena.find(p, out) : registry_find(p, out);
}
Range arena_range(uintptr_t p) {
  AllocInfo a;
  return arena_find(p, &a) ? a.range : Range{};
}
uint32_t arena_fetch_mark(uintptr_t p, uint32_t flags) {
  Arena& arena = Arena::get();
  return arena.owns(p) ? arena.fetch_mark(p, flags) : registry_fetch_mark(p, flags);
}
void arena_mark(uintptr_t p, uint32_t flags) { arena_fetch_mark(p, flags); }
Range arena_window() { return Arena::get().window(); }
uint64_t arena_host_allocations() { return Arena::get().host() + registry_host_allocations(); }
uint64_t arena_managed_allocations() { return Arena::get().managed() + registry_managed_allocations(); }
ArenaStats arena_stats() { return Arena::get().stats(); }

bool charge_memory(size_t bytes) { return Arena::get().charge(bytes); }
void discharge_memory(size_t bytes) { Arena::get().discharge(bytes); }

}  // namespace gw::rt
