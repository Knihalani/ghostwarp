// Address space is one reserved window cut into granules of 2 MB. A block is a run of granules; the runs, used and free, form a list in address order. The list
// and the per-granule bytes live in their own mapping, because this code runs inside malloc.
#include "osbypass/bigheap.h"

#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstring>

#include "osbypass/copy.h"

namespace gw::os {
namespace detail { constinit Window g_big_window{uintptr_t(1) << 63, 0}; }  // no address minus 2^63 is small

namespace {

constexpr size_t kGranule = 2u << 20;
constexpr uint32_t kNone = ~0u, kMaxRuns = 1u << 16;

struct Run { uint32_t first, count, prev, next; uint32_t used; uint32_t offset; size_t bytes; };  // block: starts `offset` behind the run
enum Page : uint8_t { kUntouched = 0, kWarm = 1, kInUse = 2 };        // untouched: reads as zero

class Errno {
  int e_ = errno;
 public:
  ~Errno() { errno = e_; }
};

class Heap {
 public:
  void* allocate(size_t bytes, size_t offset, size_t room, bool zero);  // room: bytes to reserve, offset included
  void release(void* p, bool empty = false);   // empty: its pages are gone already
  void* resize(void* p, size_t bytes);
  size_t size(const void* p);
  void trim();
  BigStats stats() { Lock l(mu_); return stats_; }

  void lock() { pthread_mutex_lock(&mu_); }
  void unlock() { pthread_mutex_unlock(&mu_); }

 private:
  struct Lock {
    pthread_mutex_t& m;
    explicit Lock(pthread_mutex_t& m) : m(m) { pthread_mutex_lock(&m); }
    ~Lock() { pthread_mutex_unlock(&m); }
  };
  bool ready();
  uint32_t find(const void* p) const;
  uint32_t new_run();
  void drop_run(uint32_t r);
  void split(uint32_t r, uint32_t count);
  uint32_t best(uint32_t count) const;
  bool claim(uint32_t first, uint32_t count, bool* warm, bool* cold);
  char* address(uint32_t g) const { return reinterpret_cast<char*>(detail::g_big_window.lo.load(std::memory_order_relaxed)) + size_t(g) * kGranule; }

  pthread_mutex_t mu_ = PTHREAD_MUTEX_INITIALIZER;
  enum { kNew, kReady, kDead } state_ = kNew;
  Run* runs_ = nullptr;
  uint32_t* owner_ = nullptr;      // granule -> run, valid for the first granule of a run
  uint8_t* page_ = nullptr;        // granule -> Page
  uint32_t granules_ = 0, nruns_ = 0, spare_ = kNone;
  uint32_t high_ = 0;              // granules behind this one were never used
  size_t cache_limit_ = 0, ram_ = 0;
  BigStats stats_{};
};

std::atomic<BigHook> g_hook{nullptr};
constinit Heap g_heap;             // malloc runs before constructors do

bool Heap::ready() {
  if (state_ != kNew) return state_ == kReady;
  state_ = kDead;
  ram_ = size_t(sysconf(_SC_PHYS_PAGES)) * size_t(sysconf(_SC_PAGESIZE));
  cache_limit_ = ram_ / 4;
  size_t window = size_t(1) << 38;
  while (window < ram_ * 4) window *= 2;
  char* base = nullptr;
  for (; window >= (size_t(1) << 30); window /= 2) {  // a process may have a limit on address space
    void* p = mmap(nullptr, window + kGranule, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) continue;
    base = reinterpret_cast<char*>((uintptr_t(p) + kGranule - 1) & ~uintptr_t(kGranule - 1));
    break;
  }
  if (!base) return false;
  granules_ = uint32_t(window / kGranule);
  const size_t tables = kMaxRuns * sizeof(Run) + granules_ * (sizeof(uint32_t) + 1);
  void* t = mmap(nullptr, tables, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (t == MAP_FAILED) {
    munmap(base, window);
    return false;
  }
  runs_ = static_cast<Run*>(t);
  owner_ = reinterpret_cast<uint32_t*>(runs_ + kMaxRuns);
  page_ = reinterpret_cast<uint8_t*>(owner_ + granules_);
  runs_[0] = {0, granules_, kNone, kNone, 0, 0, 0};
  nruns_ = 1;
  detail::g_big_window.lo.store(uintptr_t(base), std::memory_order_relaxed);
  detail::g_big_window.bytes.store(window, std::memory_order_release);
  state_ = kReady;
  return true;
}

uint32_t Heap::new_run() {
  if (spare_ != kNone) {
    const uint32_t r = spare_;
    spare_ = runs_[r].next;
    return r;
  }
  return nruns_ < kMaxRuns ? nruns_++ : kNone;
}
void Heap::drop_run(uint32_t r) {
  Run& x = runs_[r];
  if (x.prev != kNone) runs_[x.prev].next = x.next;
  if (x.next != kNone) runs_[x.next].prev = x.prev;
  x.next = spare_;
  x.used = 0;
  x.count = 0;
  spare_ = r;
}

// Cuts run r after `count` granules if there is a rest and a record for it.
void Heap::split(uint32_t r, uint32_t count) {
  if (runs_[r].count == count) return;
  const uint32_t n = new_run();
  if (n == kNone) return;          // the block just gets more address space than it needs
  Run& x = runs_[r];
  runs_[n] = {x.first + count, x.count - count, r, x.next, 0, 0, 0};
  if (x.next != kNone) runs_[x.next].prev = n;
  x.next = n;
  x.count = count;
}

// The smallest free run that fits; among equals the one whose pages are warm.
uint32_t Heap::best(uint32_t count) const {
  uint32_t found = kNone;
  uint64_t score = ~uint64_t(0);
  for (uint32_t r = 0; r != kNone; r = runs_[r].next) {
    const Run& x = runs_[r];
    if (x.used || x.count < count) continue;
    const uint64_t s = uint64_t(x.count) * 2 + (page_[x.first] != kWarm);
    if (s < score) score = s, found = r;
  }
  return found;
}

uint32_t Heap::find(const void* p) const {
  if (state_ != kReady || !big_owns(p)) return kNone;
  const auto g = uint32_t((uintptr_t(p) - uintptr_t(address(0))) / kGranule);
  const uint32_t r = owner_[g];
  if (r >= nruns_ || !runs_[r].used || runs_[r].first != g || address(g) + runs_[r].offset != p) return kNone;
  return r;
}

void* Heap::allocate(size_t bytes, size_t offset, size_t room, bool zero) {
  bool warm = false, cold = false;
  char* base;
  size_t whole;
  {
    Lock l(mu_);
    if (!ready() || bytes > ram_) return nullptr;
    const auto count = uint32_t((room + kGranule - 1) / kGranule);
    const uint32_t r = best(count);
    if (r == kNone) return nullptr;
    split(r, count);
    Run& x = runs_[r];
    base = address(x.first);
    if (!claim(x.first, x.count, &warm, &cold)) return nullptr;
    x.used = 1;
    x.offset = uint32_t(offset);
    x.bytes = size_t(x.count) * kGranule - offset;
    owner_[x.first] = r;
    whole = size_t(x.count) * kGranule;
    stats_.live += whole;
    stats_.allocs++;
    stats_.warm_allocs += !cold;
  }
  if (cold) if (const BigHook hook = g_hook.load(std::memory_order_acquire)) hook(base, whole, true);
  if (zero && warm) fill(fill_route(bytes, 1), base + offset, 0, bytes);
  return base + offset;
}

// Marks granules as used and makes them accessible. They stay as they are if that fails.
bool Heap::claim(uint32_t first, uint32_t count, bool* warm, bool* cold) {
  for (uint32_t g = first; g < first + count; g++) (page_[g] == kWarm ? *warm : *cold) = true;
  if (first + count > high_) {     // from here on nothing was ever used, and all of it is one untouched run
    const uint32_t from = high_ > first ? high_ : first;
    char* p = address(from);
    const size_t n = size_t(first + count - from) * kGranule;
    if (mprotect(p, n, PROT_READ | PROT_WRITE) != 0) return false;
    madvise(p, n, MADV_HUGEPAGE);
    high_ = first + count;
  }
  for (uint32_t g = first; g < first + count; g++) {
    if (page_[g] == kWarm) stats_.cached -= kGranule;
    page_[g] = kInUse;
  }
  return true;
}

void Heap::release(void* p, bool empty) {
  uint32_t r, first, count;
  bool keep = false;
  {
    Lock l(mu_);
    r = find(p);
    if (r == kNone) return;
    first = runs_[r].first, count = runs_[r].count;
    keep = !empty && stats_.cached + size_t(count) * kGranule <= cache_limit_;
  }
  // The block still belongs to the caller here, so the slow part runs without the lock.
  if (const BigHook hook = g_hook.load(std::memory_order_acquire)) hook(address(first), count * kGranule, false);
  if (keep && madvise(address(first), count * kGranule, MADV_FREE) != 0) keep = false;
  if (!keep && !empty) madvise(address(first), count * kGranule, MADV_DONTNEED);
  Lock l(mu_);
  Run& x = runs_[r];
  x.used = 0;
  stats_.live -= size_t(count) * kGranule;
  if (keep) stats_.cached += size_t(count) * kGranule;
  std::memset(page_ + first, keep ? kWarm : kUntouched, count);
  if (x.next != kNone && !runs_[x.next].used) {
    x.count += runs_[x.next].count;
    drop_run(x.next);
  }
  if (x.prev != kNone && !runs_[x.prev].used) {
    runs_[x.prev].count += x.count;
    drop_run(r);
  }
}

void* Heap::resize(void* p, size_t bytes) {
  size_t offset, have;
  uint32_t first, count, want;
  {
    Lock l(mu_);
    const uint32_t r = find(p);
    if (r == kNone || bytes > ram_) return nullptr;
    Run& x = runs_[r];
    offset = x.offset;
    have = x.bytes;
    want = uint32_t((offset + bytes + kGranule - 1) / kGranule);
    if (bytes <= have && want * 2 >= x.count) return p;
    if (bytes > have && x.next != kNone && !runs_[x.next].used && x.count + runs_[x.next].count >= want) {  // grow in place
      const uint32_t n = x.next;
      split(n, want - x.count);
      const uint32_t got = runs_[n].count;
      bool warm = false, cold = false;
      if (claim(runs_[n].first, got, &warm, &cold)) {
        drop_run(n);
        x.count += got;
        x.bytes += size_t(got) * kGranule;
        stats_.live += size_t(got) * kGranule;
        return p;
      }
    }
    first = x.first, count = x.count;
  }
  char* q = static_cast<char*>(allocate(bytes, offset, offset + bytes, false));
  if (!q) return nullptr;
  // Move page tables. MREMAP_DONTUNMAP leaves the old range mapped and empty: a hole could be taken by an mmap() of another thread.
  const size_t move = size_t(count < want ? count : want) * kGranule;
  const bool moved = mremap(address(first), move, move, MREMAP_MAYMOVE | MREMAP_FIXED | MREMAP_DONTUNMAP, q - offset) != MAP_FAILED;
  if (!moved) copy(copy_route(have, 1), q, p, have < bytes ? have : bytes);    // the range consists of several mappings, or an old kernel
  release(p, moved && move == size_t(count) * kGranule);
  return q;
}

size_t Heap::size(const void* p) {
  Lock l(mu_);
  const uint32_t r = find(p);
  return r == kNone ? 0 : runs_[r].bytes;
}

void Heap::trim() {
  Lock l(mu_);
  for (uint32_t g = 0; g < high_; g++) {
    if (page_[g] != kWarm) continue;
    uint32_t n = 0;
    while (g + n < high_ && page_[g + n] == kWarm) page_[g + n++] = kUntouched;
    madvise(address(g), n * kGranule, MADV_DONTNEED);
    stats_.cached -= n * kGranule;
    g += n;
  }
}

// Offsets inside the 2 MB page: arrays that lie at equal offsets modulo 4 KB slow each other down, see runtime/arena.h.
// The room for all colours is reserved whatever the colour is: a block must fit into the place that another one of its size has left. Blocks below 16 MB get a
// colour only if that takes no additional page.
constexpr size_t kColours = 8, kColourStep = 1536;
size_t room_for(size_t bytes) { return bytes >= 16u << 20 ? bytes + (kColours - 1) * kColourStep : bytes; }
size_t next_colour(size_t bytes, size_t align) {
  static std::atomic<uint32_t> seq{0};
  const size_t c = seq.fetch_add(1, std::memory_order_relaxed) % kColours * kColourStep;
  const size_t slack = -room_for(bytes) % kGranule + (room_for(bytes) - bytes);
  return align > 512 || c > slack ? 0 : c;
}

__attribute__((constructor)) void survive_fork() {
  pthread_atfork([] { g_heap.lock(); }, [] { g_heap.unlock(); }, [] { g_heap.unlock(); });
}

}  // namespace

void* big_alloc(size_t bytes, size_t align, bool zero) noexcept {
  Errno keep;
  if (bytes < kBigBlock || align > kGranule) return nullptr;
  return g_heap.allocate(bytes, next_colour(bytes, align), room_for(bytes), zero);
}
void* big_alloc_at(size_t bytes, uintptr_t congruent_to) noexcept {
  Errno keep;
  return bytes < kBigBlock ? nullptr : g_heap.allocate(bytes, congruent_to % kGranule, congruent_to % kGranule + bytes, false);
}
void big_free(void* p) noexcept { Errno keep; g_heap.release(p); }
void* big_realloc(void* p, size_t bytes) noexcept { Errno keep; return bytes < kBigBlock ? nullptr : g_heap.resize(p, bytes); }
size_t big_size(const void* p) noexcept { return g_heap.size(p); }
BigStats big_stats() noexcept { return g_heap.stats(); }
void big_set_hook(BigHook fn) noexcept { g_hook.store(fn, std::memory_order_release); }
void big_trim() noexcept { Errno keep; g_heap.trim(); }

}  // namespace gw::os
