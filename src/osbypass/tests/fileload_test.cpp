#include "osbypass/fileload.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <vector>

using namespace gw::os;

namespace {

void on_threads(uint32_t n, void (*fn)(void*, uint32_t), void* ctx) {
  std::atomic<uint32_t> next{0};
  auto work = [&] { for (uint32_t i; (i = next.fetch_add(1)) < n;) fn(ctx, i); };
  std::thread a(work), b(work);
  work();
  a.join();
  b.join();
}

struct File {
  int fd;
  std::vector<char> bytes;
  explicit File(size_t n) : bytes(n) {
    char name[] = "/var/tmp/gw_load_XXXXXX";      // /tmp may be a tmpfs, which has no direct I/O
    fd = mkstemp(name);
    unlink(name);
    std::mt19937_64 rng(1);
    for (size_t i = 0; i + 8 <= n; i += 8) { const uint64_t x = rng(); std::memcpy(&bytes[i], &x, 8); }
    for (size_t o = 0; o < n;) o += size_t(pwrite(fd, &bytes[o], n - o, off_t(o)));
    fsync(fd);
  }
  ~File() { close(fd); }
  void evict() { posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); }
};

TEST(FileLoad, AnyOffsetLengthAndAlignment) {
  const size_t n = (40u << 20) + 1234;
  File f(n);
  std::vector<char> mem(n + 2 * 4096);
  std::mt19937_64 rng(2);
  for (int k = 0; k < 24; k++) {
    if (k % 2) f.evict();
    size_t off = rng() % (n / 2), len = rng() % (n - off) + (k % 3 == 0 ? 0 : 1);
    len = std::min(len, n - off);
    if (k == 1) off = 0, len = n;
    if (k == 2) len = 1;
    const ParallelFor par = k % 5 ? on_threads : nullptr;
    char* d = mem.data() + 1 + rng() % 4096;
    std::memset(mem.data(), 0x33, mem.size());
    ASSERT_EQ(load_file(f.fd, off, d, len, par), 0) << k;
    ASSERT_EQ(std::memcmp(d, &f.bytes[off], len), 0) << k << " off=" << off << " len=" << len;
    EXPECT_EQ(d[-1], 0x33);
    EXPECT_EQ(d[len], 0x33);

    if (k % 4 == 1) f.evict();
    if (!len) continue;
    char* m = static_cast<char*>(map_file(f.fd, off, len, par));
    ASSERT_NE(m, nullptr) << k << " " << strerror(errno);
    EXPECT_EQ(uintptr_t(m) % 4096, off % 4096);
    ASSERT_EQ(std::memcmp(m, &f.bytes[off], len), 0) << k;
    std::memset(m, 0, len);                            // private: the file keeps its contents, see the next round
    unmap_file(m, len);
  }
}

TEST(FileLoad, SeesUnwrittenChangesAndReportsErrors) {
  File f(16u << 20);
  f.evict();
  std::memset(&f.bytes[5000], 7, 100000);
  ASSERT_EQ(pwrite(f.fd, &f.bytes[5000], 100000, 5000), 100000);          // dirty in the page cache, not on the disk
  std::vector<char> d(f.bytes.size());
  ASSERT_EQ(load_file(f.fd, 0, d.data(), d.size()), 0);
  EXPECT_EQ(d, f.bytes);
  EXPECT_EQ(load_file(f.fd, 1, d.data(), d.size()), EIO);
  EXPECT_EQ(load_file(-1, 0, d.data(), 10), EBADF);
  EXPECT_EQ(load_file(f.fd, 1u << 20, d.data(), 0), 0);
  EXPECT_EQ(map_file(f.fd, 1, d.size()), nullptr);
  EXPECT_EQ(errno, EIO);
  EXPECT_EQ(map_file(f.fd, 0, 0), nullptr);
  int pipe_fds[2];
  ASSERT_EQ(pipe(pipe_fds), 0);
  EXPECT_EQ(load_file(pipe_fds[0], 0, d.data(), 10), ESPIPE);
  EXPECT_EQ(map_file(pipe_fds[0], 0, 10), nullptr);
  close(pipe_fds[0]);
  close(pipe_fds[1]);
}

}  // namespace
