#include "osbypass/fileload.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <iterator>

#ifndef MADV_POPULATE_READ            // Linux 5.14
#define MADV_POPULATE_READ 22
#endif
#ifndef SYS_cachestat                 // Linux 6.5
#define SYS_cachestat 451
#endif

namespace gw::os {
namespace {

constexpr size_t kPage = 4096, kBlock = 1u << 20;
constexpr uint32_t kStreams = 4;     // from a disk: this many sequential readers side by side

int read_all(int fd, char* d, size_t n, uint64_t off) {
  while (n) {
    const ssize_t r = pread(fd, d, std::min(n, size_t(1) << 30), off_t(off));
    if (r < 0 && errno == EINTR) continue;
    if (r < 0) return errno;
    if (r == 0) return EIO;
    d += r, n -= size_t(r), off += uint64_t(r);
  }
  return 0;
}

// Is most of the range in the page cache? True if the kernel does not say.
bool cached(int fd, uint64_t off, size_t n) {
  struct { uint64_t off, len; } range{off, n};
  struct { uint64_t cache, dirty, writeback, evicted, recently_evicted; } st{};
  if (syscall(SYS_cachestat, fd, &range, &st, 0) != 0) return true;
  return st.cache >= n / kPage / 2;
}

// 0, or an errno value if fd is a regular file that ends before off + n.
int check_size(int fd, uint64_t off, size_t n, bool* regular) {
  struct stat st;
  if (fstat(fd, &st) != 0) return errno;
  *regular = S_ISREG(st.st_mode);
  if (!*regular) return 0;
  return off > uint64_t(st.st_size) || n > uint64_t(st.st_size) - off ? EIO : 0;
}

size_t streams_part(size_t n) { return (n / kStreams + kBlock) & ~(kBlock - 1); }

// Reads a range into the page cache. Reading into a buffer that is thrown away is the fastest way: 306 ms for 1 GB, against 590 ms for page faults, for
// MADV_POPULATE_READ or for POSIX_FADV_WILLNEED, which all read ahead with too little depth. The kernel sends requests to the disk that are as large as the
// read() allows, so every call asks for 16 MB; that the pieces overwrite each other is nobody's business.
int warm_cache(int fd, uint64_t off, size_t n, ParallelFor parallel) {
  struct Range { int fd; uint64_t off; size_t n, part; std::atomic<int> error{0}; } r{fd, off, n, streams_part(n)};
  parallel(kStreams, [](void* c, uint32_t i) {
    Range& r = *static_cast<Range*>(c);
    char buf[256 << 10];
    iovec same[64];
    std::fill(std::begin(same), std::end(same), iovec{buf, sizeof buf});
    for (size_t o = i * r.part, e = std::min(r.n, o + r.part); o < e;) {
      const ssize_t got = preadv(r.fd, same, int(std::min<size_t>(64, (e - o - 1) / sizeof buf + 1)), off_t(r.off + o));
      if (got < 0 && errno == EINTR) continue;
      if (got <= 0) return r.error.store(got ? errno : EIO, std::memory_order_relaxed);
      o += size_t(got);
    }
  }, &r);
  return r.error.load();
}

}  // namespace

void* map_file(int fd, uint64_t offset, size_t bytes, ParallelFor parallel) {
  bool regular = false;
  const int e = check_size(fd, offset, bytes, &regular);
  if (e || !regular || !bytes) return errno = e ? e : EINVAL, nullptr;
  const size_t skip = offset % kPage, len = skip + bytes;
  void* m = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_NORESERVE, fd, off_t(offset - skip));
  if (m == MAP_FAILED) return nullptr;
  char* p = static_cast<char*>(m) + skip;
  const bool there = cached(fd, offset, bytes);
  if (!there && !parallel) posix_fadvise(fd, off_t(offset), off_t(bytes), POSIX_FADV_WILLNEED);    // returns when the first requests are queued
  if (parallel) {
    if (!there) if (const int error = warm_cache(fd, offset, bytes, parallel)) return munmap(m, len), errno = error, nullptr;
    struct Pages { char* p; size_t n, block; } pages{static_cast<char*>(m), (len + kPage - 1) & ~(kPage - 1), 0};
    pages.block = std::max<size_t>(16 * kBlock, (pages.n / 4096 + kPage - 1) & ~(kPage - 1));
    parallel(uint32_t((pages.n + pages.block - 1) / pages.block), [](void* c, uint32_t i) {
      const Pages& x = *static_cast<Pages*>(c);
      madvise(x.p + i * x.block, std::min(x.block, x.n - i * x.block), MADV_POPULATE_READ);  // failure: the pages come by page faults
    }, &pages);
  }
  return p;
}

void unmap_file(void* p, size_t bytes) {
  const size_t skip = uintptr_t(p) % kPage;
  if (p) munmap(static_cast<char*>(p) - skip, skip + bytes);
}

int load_file(int fd, uint64_t offset, void* dst, size_t bytes, ParallelFor parallel) {
  bool regular = false;
  if (const int e = check_size(fd, offset, bytes, &regular)) return e;
  auto* d = static_cast<char*>(dst);
  if (!regular) return bytes ? ESPIPE : 0;
  if (!parallel || bytes < 2 * kBlock) return read_all(fd, d, bytes, offset);
  // Copying from the page cache is limited by the copying core. A disk wants few, long, sequential streams.
  const size_t block = cached(fd, offset, bytes) ? std::max(kBlock, bytes / 60000 + 1) : streams_part(bytes);
  struct Blocks { int fd; char* d; size_t n, size; uint64_t off; std::atomic<int> error{0}; } b{fd, d, bytes, block, offset};
  parallel(uint32_t((bytes + b.size - 1) / b.size), [](void* c, uint32_t i) {
    Blocks& b = *static_cast<Blocks*>(c);
    const size_t o = i * b.size;
    if (b.error.load(std::memory_order_relaxed)) return;
    if (const int e = read_all(b.fd, b.d + o, std::min(b.size, b.n - o), b.off + o)) b.error.store(e, std::memory_order_relaxed);
  }, &b);
  return b.error.load();
}

}  // namespace gw::os
