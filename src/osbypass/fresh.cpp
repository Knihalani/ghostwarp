#include "osbypass/fresh.h"

#include <fcntl.h>
#include <linux/magic.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>

#include "osbypass/kernel_abi.h"

namespace gw::os {
namespace {

constexpr uintptr_t kPage = 4096;

// /proc/self/pagemap of this process; a forked child opens its own.
int pagemap() {
  static int fd = -1;
  static pid_t owner = 0;
  const pid_t me = getpid();
  if (__atomic_load_n(&owner, __ATOMIC_ACQUIRE) != me) {
    const int f = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    __atomic_store_n(&fd, f, __ATOMIC_RELAXED);        // threads that race here each open one: a leak of a few descriptors at most
    __atomic_store_n(&owner, me, __ATOMIC_RELEASE);
  }
  return __atomic_load_n(&fd, __ATOMIC_RELAXED);
}

// One entry of 8 bytes per page: bit 63 present, bit 62 swapped. Works on every kernel, at 1/512 of the size of the memory. Some programs close all descriptors they
// do not know and then use the numbers for files of their own, so this looks at what it is reading. (The ioctl fails on other files.)
bool absent_by_reading(int fd, uintptr_t lo, uintptr_t hi) {
  struct statfs fs;
  struct stat st, want;
  if (fstatfs(fd, &fs) != 0 || fs.f_type != PROC_SUPER_MAGIC || fstat(fd, &st) != 0 || stat("/proc/self/pagemap", &want) != 0 || st.st_ino != want.st_ino) return false;
  uint64_t e[512];
  while (lo < hi) {
    const size_t n = std::min<size_t>((hi - lo) / kPage, 512);
    if (pread(fd, e, n * 8, off_t(lo / kPage * 8)) != ssize_t(n * 8)) return false;
    uint64_t any = 0;
    for (size_t i = 0; i < n; i++) any |= e[i];
    if (any >> 62) return false;
    lo += n * kPage;
  }
  return true;
}

}  // namespace

bool reads_as_zero(const void* p, size_t bytes) noexcept {
  const int e = errno;
  const int fd = pagemap();
  if (fd < 0) return errno = e, false;
  const uintptr_t lo = uintptr_t(p) & ~(kPage - 1), hi = (uintptr_t(p) + bytes + kPage - 1) & ~(kPage - 1);
  static bool no_scan = false;
  bool absent = false;
  if (!__atomic_load_n(&no_scan, __ATOMIC_RELAXED)) {
    page_region found;
    pm_scan_arg a{};
    a.size = sizeof a;
    a.start = lo;
    a.end = hi;
    a.vec = reinterpret_cast<uintptr_t>(&found);
    a.vec_len = 1;
    a.max_pages = 1;                                   // stops at the first page that exists
    a.category_anyof_mask = PAGE_IS_PRESENT | PAGE_IS_SWAPPED;
    a.return_mask = PAGE_IS_PRESENT;
    const int n = ioctl(fd, PAGEMAP_SCAN, &a);
    if (n >= 0) {
      absent = n == 0 && a.walk_end >= hi;
    } else if (errno == ENOTTY || errno == EINVAL) {   // Linux before 6.7
      __atomic_store_n(&no_scan, true, __ATOMIC_RELAXED);
      absent = absent_by_reading(fd, lo, hi);
    }
  } else {
    absent = absent_by_reading(fd, lo, hi);
  }
  errno = e;
  return absent;
}

}  // namespace gw::os
