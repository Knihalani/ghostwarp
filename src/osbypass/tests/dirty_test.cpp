#include "osbypass/dirty.h"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <random>
#include <set>
#include <thread>

using namespace gw::os;

namespace {

constexpr size_t kPage = 4096;

struct Map {
  char* p;
  size_t n;
  explicit Map(size_t n, int flags = MAP_PRIVATE) : n(n) { p = static_cast<char*>(mmap(nullptr, n, PROT_READ | PROT_WRITE, flags | MAP_ANONYMOUS, -1, 0)); }
  ~Map() { munmap(p, n); }
};
std::set<size_t> pages(const std::vector<Span>& v, const char* base) {
  std::set<size_t> s;
  for (const Span& r : v) for (uintptr_t a = r.lo; a < r.hi; a += kPage) s.insert((a - uintptr_t(base)) / kPage);
  return s;
}

class Dirty : public testing::Test {
 protected:
  void SetUp() override { if (!dirty_tracking_available()) GTEST_SKIP() << "the kernel has no asynchronous write protection"; }
};

TEST_F(Dirty, ReportsExactlyTheWrittenPages) {
  for (bool huge : {false, true}) {
    Map m(16u << 20);
    if (huge) madvise(m.p, m.n, MADV_HUGEPAGE);
    std::mt19937 rng(1);
    for (size_t i = 0; i < m.n; i += kPage) if (rng() % 2) m.p[i] = 1;   // some pages exist, others do not
    auto t = DirtyTracker::start(m.p, m.n);
    ASSERT_NE(t, nullptr);
    for (int round = 0; round < 50; round++) {
      std::set<size_t> want;
      volatile char sink = 0;
      for (int k = int(rng() % 40); k > 0; k--) {
        const size_t at = rng() % m.n;
        if (rng() % 3) m.p[at]++, want.insert(at / kPage); else sink = sink + m.p[at];
      }
      std::vector<Span> got;
      ASSERT_TRUE(t->collect(&got));
      const auto have = pages(got, m.p);
      for (const size_t p : want) ASSERT_TRUE(have.count(p)) << "lost page " << p << " huge=" << huge;
      if (!huge) ASSERT_EQ(have, want);
    }
  }
}

TEST_F(Dirty, SeesWritesOfTheKernel) {
  Map m(64 * kPage);
  std::memset(m.p, 1, m.n);
  auto t = DirtyTracker::start(m.p, m.n);
  ASSERT_NE(t, nullptr);
  const int fd = open("/dev/zero", O_RDONLY);
  ASSERT_EQ(read(fd, m.p + 5 * kPage + 7, 2 * kPage), ssize_t(2 * kPage));   // no EFAULT, no signal
  close(fd);
  std::vector<Span> got;
  ASSERT_TRUE(t->collect(&got));
  EXPECT_EQ(pages(got, m.p), (std::set<size_t>{5, 6, 7}));
}

TEST_F(Dirty, RacingWritesAreNeverLost) {
  Map m(256 * kPage);
  std::memset(m.p, 0, m.n);
  auto t = DirtyTracker::start(m.p, m.n);
  ASSERT_NE(t, nullptr);
  std::atomic<bool> stop{false};
  std::vector<std::thread> w;
  for (int k = 0; k < 3; k++) {
    w.emplace_back([&, k] {
      std::mt19937 rng(k);
      while (!stop.load(std::memory_order_relaxed)) {
        auto* c = reinterpret_cast<std::atomic<uint32_t>*>(m.p + rng() % 256 * kPage + k * 64);
        c->fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  // A mirror that copies only reported pages must end up equal.
  std::vector<char> mirror(m.n, 0);
  auto update = [&] {
    std::vector<Span> got;
    EXPECT_TRUE(t->collect(&got));
    for (const Span& r : got) {
      for (uintptr_t p = r.lo; p < r.hi; p += 4) {
        const uint32_t v = reinterpret_cast<std::atomic<uint32_t>*>(p)->load(std::memory_order_relaxed);
        std::memcpy(mirror.data() + (p - uintptr_t(m.p)), &v, 4);
      }
    }
  };
  for (int i = 0; i < 2000; i++) update();
  stop = true;
  for (auto& x : w) x.join();
  update();
  EXPECT_EQ(std::memcmp(mirror.data(), m.p, m.n), 0);
}

TEST_F(Dirty, NoticesReplacedMemoryAndRefusesShared) {
  Map s(16 * kPage, MAP_SHARED);
  EXPECT_EQ(DirtyTracker::start(s.p, s.n), nullptr);
  Map m(16 * kPage);
  std::memset(m.p, 1, m.n);
  auto t = DirtyTracker::start(m.p, m.n);
  ASSERT_NE(t, nullptr);
  ASSERT_NE(mmap(m.p + 4 * kPage, kPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0), MAP_FAILED);
  std::vector<Span> got;
  const bool known = t->collect(&got);
  EXPECT_TRUE(!known || pages(got, m.p).count(4));
  // Discarded contents count as written.
  auto u = DirtyTracker::start(m.p, m.n);
  ASSERT_NE(u, nullptr);
  madvise(m.p + 8 * kPage, kPage, MADV_DONTNEED);
  got.clear();
  EXPECT_TRUE(!u->collect(&got) || pages(got, m.p).count(8));
}

TEST_F(Dirty, ChildOfForkDoesNotTouchTheParent) {
  Map m(16 * kPage);
  std::memset(m.p, 1, m.n);
  auto t = DirtyTracker::start(m.p, m.n);
  ASSERT_NE(t, nullptr);
  const pid_t pid = fork();
  if (pid == 0) {
    std::vector<Span> got;
    m.p[0] = 9;
    _exit(t->collect(&got) || dirty_tracking_available() ? 1 : 0);
  }
  int status = 1;
  waitpid(pid, &status, 0);
  EXPECT_EQ(status, 0);
  m.p[3 * kPage] = 2;
  std::vector<Span> got;
  if (t->collect(&got)) EXPECT_TRUE(pages(got, m.p).count(3));
}

}  // namespace
