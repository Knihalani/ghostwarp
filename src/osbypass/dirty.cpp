#include "osbypass/dirty.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>

#include "osbypass/kernel_abi.h"

namespace gw::os {
namespace {

constexpr uintptr_t kPage = 4096;

struct Fds {
  int uffd = -1, pagemap = -1;
  Fds() {
    // USER_MODE_ONLY is what an unprivileged process may have. It restricts who can be made to wait for a fault handler; nobody waits here.
    uffd = int(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY));
    if (uffd < 0) return;
    uffdio_api api{};
    api.api = UFFD_API;
    api.features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED;
    if (ioctl(uffd, UFFDIO_API, &api) == 0) pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (pagemap < 0) {
      close(uffd);
      uffd = -1;
    }
  }
};
// Belongs to the address space, so a fork()ed child must not use it: its ioctls would act on the parent.
const Fds& fds() { static const Fds f; return f; }
const pid_t g_pid = getpid();

// True if [lo, hi) is completely mapped and belongs to this process alone: private and not a file. Pages of a private file mapping that were not written yet change
// when somebody writes to the file.
bool private_memory(uintptr_t lo, uintptr_t hi) {
  FILE* f = std::fopen("/proc/self/maps", "re");
  if (!f) return false;
  char line[512];
  bool start_of_line = true, ok = true;
  while (ok && lo < hi && std::fgets(line, sizeof line, f)) {
    unsigned long a, b, inode;
    char perm[5] = {};
    if (start_of_line && std::sscanf(line, "%lx-%lx %4s %*s %*s %lu", &a, &b, perm, &inode) == 4 && b > lo) {
      if (a > lo || perm[3] != 'p' || inode != 0) ok = false;
      lo = b;
    }
    size_t n = 0;
    while (line[n]) n++;
    start_of_line = n && line[n - 1] == '\n';
  }
  std::fclose(f);
  return ok && lo >= hi;
}

// One pass over the range; every written page is reported and protected again. False: some page is no longer under our protection.
bool scan(Span r, std::vector<Span>* out) {
  page_region regions[128];
  pm_scan_arg a{};
  a.size = sizeof a;
  a.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
  a.start = r.lo;
  a.end = r.hi;
  a.vec = reinterpret_cast<uintptr_t>(regions);
  a.vec_len = 128;
  a.category_mask = PAGE_IS_WRITTEN;
  a.return_mask = PAGE_IS_WRITTEN;
  while (a.start < a.end) {
    const int n = ioctl(fds().pagemap, PAGEMAP_SCAN, &a);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (out) {
      for (int i = 0; i < n; i++) {
        if (!out->empty() && out->back().hi == regions[i].start) out->back().hi = regions[i].end;
        else out->push_back({regions[i].start, regions[i].end});
      }
    }
    a.start = a.walk_end;
  }
  return true;
}

bool probe() {
  if (fds().uffd < 0) return false;
  void* m = mmap(nullptr, 2 * kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED) return false;
  bool ok = false;
  if (auto t = DirtyTracker::start(m, 2 * kPage)) {
    std::vector<Span> w;
    ok = t->collect(&w) && w.empty();
    static_cast<volatile char*>(m)[kPage] = 1;
    ok = ok && t->collect(&w) && w.size() == 1 && w[0].lo == uintptr_t(m) + kPage && w[0].hi == uintptr_t(m) + 2 * kPage;
  }
  munmap(m, 2 * kPage);
  return ok;
}

}  // namespace

bool dirty_tracking_available() {
  static const bool ok = probe();
  return ok && getpid() == g_pid;
}

std::unique_ptr<DirtyTracker> DirtyTracker::start(const void* p, size_t bytes) {
  const Span r{uintptr_t(p) & ~(kPage - 1), (uintptr_t(p) + bytes + kPage - 1) & ~(kPage - 1)};
  if (!bytes || fds().uffd < 0 || getpid() != g_pid || !private_memory(r.lo, r.hi)) return nullptr;
  uffdio_register reg{};
  reg.range = {r.lo, r.hi - r.lo};
  reg.mode = UFFDIO_REGISTER_MODE_WP;
  if (ioctl(fds().uffd, UFFDIO_REGISTER, &reg) != 0) return nullptr;
  std::unique_ptr<DirtyTracker> t(new DirtyTracker);
  t->range_ = r;
  t->alive_ = true;
  if (!scan(r, nullptr)) return nullptr;
  return t;
}

DirtyTracker::~DirtyTracker() {
  if (!alive_ || getpid() != g_pid) return;
  uffdio_range r{range_.lo, range_.hi - range_.lo};
  ioctl(fds().uffd, UFFDIO_UNREGISTER, &r);  // drops the protection as well
}

bool DirtyTracker::collect(std::vector<Span>* written) {
  if (!alive_ || getpid() != g_pid) return false;
  if (scan(range_, written)) return true;
  alive_ = false;
  uffdio_range r{range_.lo, range_.hi - range_.lo};
  ioctl(fds().uffd, UFFDIO_UNREGISTER, &r);
  return false;
}

}  // namespace gw::os
