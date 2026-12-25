#include "osbypass/prefault.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#ifndef MADV_POPULATE_WRITE
#define MADV_POPULATE_WRITE 23
#endif

namespace gw::os {
namespace {

constexpr uintptr_t kHuge = 2u << 20;
constexpr int kSlots = 32;

struct Work { uintptr_t next, hi; };
struct Queue {
  std::atomic_flag busy = ATOMIC_FLAG_INIT;
  Work slot[kSlots] = {};
  int first = 0;                                       // oldest request first: it will be needed first
  void lock() { while (busy.test_and_set(std::memory_order_acquire)) __builtin_ia32_pause(); }
  void unlock() { busy.clear(std::memory_order_release); }
};
Queue g_queue;
alignas(128) std::atomic<uint32_t> g_open{0};          // slots with work: the only thing idle threads look at
alignas(128) std::atomic<uint64_t> g_pages{0};
std::atomic<void (*)()> g_wake{nullptr};
std::atomic<bool> g_dead{false};                       // the kernel does not know MADV_POPULATE_WRITE (before 5.14)

// First number in a small file, or in the line of it that starts with `key`. ~0 if there is none ("max").
size_t number_in(const char* path, const char* key = nullptr) {
  char buf[4096];
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return ~size_t(0);
  const ssize_t n = read(fd, buf, sizeof buf - 1);
  close(fd);
  if (n <= 0) return ~size_t(0);
  buf[n] = 0;
  const char* p = buf;
  if (key) {
    p = std::strstr(buf, key);
    if (!p) return ~size_t(0);
    p += std::strlen(key);
  }
  while (*p == ' ') p++;
  return *p >= '0' && *p <= '9' ? std::strtoull(p, nullptr, 10) : ~size_t(0);
}

}  // namespace

size_t spare_memory() noexcept {
  const size_t kb = number_in("/proc/meminfo", "MemAvailable:");
  size_t spare = kb == ~size_t(0) ? 0 : kb * 1024;
  for (const auto& [limit, used] : {std::pair{"/sys/fs/cgroup/memory.max", "/sys/fs/cgroup/memory.current"},
                                    std::pair{"/sys/fs/cgroup/memory/memory.limit_in_bytes", "/sys/fs/cgroup/memory/memory.usage_in_bytes"}}) {
    const size_t max = number_in(limit), now = number_in(used);
    if (max != ~size_t(0) && now != ~size_t(0)) spare = std::min(spare, max > now ? max - now : 0);
  }
  return spare;
}

void prefault_request(void* p, size_t bytes) noexcept {
  const auto wake = g_wake.load(std::memory_order_acquire);
  if (!wake || g_dead.load(std::memory_order_relaxed)) return;
  const int e = errno;
  uintptr_t lo = (uintptr_t(p) + kHuge - 1) & ~(kHuge - 1), hi = (uintptr_t(p) + bytes) & ~(kHuge - 1);
  if (hi > lo) hi = lo + (std::min<size_t>(hi - lo, spare_memory() / 4) & ~(kHuge - 1));
  errno = e;
  if (hi <= lo) return;
  g_queue.lock();
  if (g_open.load(std::memory_order_relaxed) < kSlots) {
    int i = g_queue.first;
    while (g_queue.slot[i].next < g_queue.slot[i].hi) i = (i + 1) % kSlots;
    g_queue.slot[i] = {lo, hi};
    g_open.fetch_add(1, std::memory_order_release);
  }
  g_queue.unlock();
  wake();
}
void prefault_set_wake(void (*wake)()) noexcept { g_wake.store(wake, std::memory_order_release); }

bool prefault_host_heap() noexcept {
  using Hook = void (*)(void*, size_t, bool);
  const auto set = reinterpret_cast<void (*)(Hook)>(dlsym(RTLD_DEFAULT, "gw_host_hook"));   // interpose.cpp
  if (set) set([](void* p, size_t n, bool fresh) { fresh ? prefault_request(p, n) : prefault_cancel(p, n); });
  return set != nullptr;
}

void prefault_cancel(void* p, size_t bytes) noexcept {
  if (g_open.load(std::memory_order_acquire) == 0) return;
  const uintptr_t lo = uintptr_t(p), hi = lo + bytes;
  g_queue.lock();
  for (Work& w : g_queue.slot) {
    if (w.next >= w.hi || w.hi <= lo || w.next >= hi) continue;
    w = {};                                            // the rest of a request that is only partly freed is a lost hint, nothing more
    g_open.fetch_sub(1, std::memory_order_relaxed);
  }
  g_queue.unlock();
}

bool prefault_pending() noexcept { return g_open.load(std::memory_order_acquire) != 0; }

bool prefault_step() noexcept {
  if (!prefault_pending()) return false;
  uintptr_t page = 0;
  g_queue.lock();
  for (int k = 0; k < kSlots; k++) {
    Work& w = g_queue.slot[(g_queue.first + k) % kSlots];
    if (w.next >= w.hi) continue;
    page = w.next;
    w.next += kHuge;
    g_queue.first = (g_queue.first + k) % kSlots;
    if (w.next >= w.hi) g_open.fetch_sub(1, std::memory_order_relaxed);
    break;
  }
  g_queue.unlock();
  if (!page) return false;
  const int e = errno;
  if (madvise(reinterpret_cast<void*>(page), kHuge, MADV_POPULATE_WRITE) == 0) {
    g_pages.fetch_add(1, std::memory_order_relaxed);
  } else if (errno == EINVAL) {
    g_dead.store(true, std::memory_order_relaxed);     // everything still queued fails the same way, quickly
  }                                                    // ENOMEM, EFAULT: the memory is gone already
  errno = e;
  return true;
}

namespace {
// The thread that held the lock does not exist in a child process, and neither do the idle threads.
__attribute__((constructor)) void survive_fork() {
  pthread_atfork(nullptr, nullptr, [] {
    for (Work& w : g_queue.slot) w = {};
    g_open.store(0, std::memory_order_relaxed);
    g_queue.unlock();
  });
}
}  // namespace

uint64_t prefault_pages() noexcept { return g_pages.load(std::memory_order_relaxed); }

}  // namespace gw::os
