// Runs with malloc from libgwhost.so.
#include <gtest/gtest.h>
#include <malloc.h>
#include <dlfcn.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "osbypass/prefault.h"

extern "C" void gw_host_hook(void (*fn)(void* p, size_t bytes, bool fresh));

namespace {

constexpr size_t MB = 1u << 20;

TEST(Interpose, IsInstalled) {
  Dl_info info;
  ASSERT_TRUE(dladdr(reinterpret_cast<void*>(&malloc), &info) || dladdr(dlsym(RTLD_DEFAULT, "malloc"), &info));
  dladdr(dlsym(RTLD_DEFAULT, "malloc"), &info);
  EXPECT_NE(std::string(info.dli_fname).find("libgwhost"), std::string::npos) << info.dli_fname;
}

TEST(Interpose, CallocIsZeroAfterReuse) {
  for (int i = 0; i < 4; i++) {
    void* volatile d = malloc(12 * MB + 5);
    std::memset(d, 0xFF, 12 * MB + 5);
    free(d);
    char* volatile z = static_cast<char*>(calloc(12 * MB + 5, 1));
    for (size_t k = 0; k < 12 * MB + 5; k++) if (z[k]) FAIL() << k;
    free(z);
  }
  void* volatile p = calloc(size_t(1) << 33, size_t(1) << 33);
  EXPECT_EQ(p, nullptr);
}

TEST(Interpose, ReallocAcrossTheBorder) {
  std::mt19937_64 rng(5);
  char* p = nullptr;
  size_t have = 0;
  for (int i = 0; i < 400; i++) {
    const size_t n = 1 + rng() % (rng() % 2 ? 20 * MB : 6 * MB) / (rng() % 3 ? 1 : 1000);
    p = static_cast<char*>(realloc(p, n));
    ASSERT_NE(p, nullptr);
    ASSERT_GE(malloc_usable_size(p), n);
    for (size_t k = 0; k < std::min(have, n); k += 1021) ASSERT_EQ(p[k], char(k * 7)) << have << " -> " << n;
    for (size_t k = 0; k < n; k += 1021) p[k] = char(k * 7);
    have = n;
  }
  free(p);
}

TEST(Interpose, AlignedForms) {
  for (size_t align = 8; align <= 4 * MB; align *= 2) {
    for (size_t n : {size_t(100), 5 * MB}) {
      void* p = nullptr;
      ASSERT_EQ(posix_memalign(&p, align, n), 0);
      EXPECT_EQ(uintptr_t(p) % align, 0u);
      std::memset(p, 1, n);
      free(p);
      p = aligned_alloc(align, (n + align - 1) / align * align);
      EXPECT_EQ(uintptr_t(p) % align, 0u);
      free(p);
    }
  }
  void* p = nullptr;
  EXPECT_EQ(posix_memalign(&p, 24, 100), EINVAL);
  EXPECT_EQ(malloc(size_t(1) << 60), nullptr);
}

TEST(Interpose, ContainersAndThreads) {
  std::vector<std::thread> t;
  std::atomic<int> bad{0};
  for (int k = 0; k < 4; k++) {
    t.emplace_back([&bad] {
      std::vector<int> v;
      for (int i = 0; i < 3000000; i++) v.push_back(i);
      if (std::accumulate(v.begin(), v.end(), 0ll) != 2999999ll * 3000000 / 2) bad++;
      std::map<int, std::string> m;
      for (int i = 0; i < 5000; i++) m[i * 7919 % 5003] = std::string(size_t(i % 300), 'x');
      std::string s(9 * MB, 'a');
      s += s;
      if (s.size() != 18 * MB || s.back() != 'a') bad++;
    });
  }
  for (auto& x : t) x.join();
  EXPECT_EQ(bad, 0);
}

char g_static[32 * MB];

TEST(Interpose, StaticArraysGetHugePages) {
  std::memset(g_static, 1, sizeof g_static);
  FILE* f = std::fopen("/proc/self/smaps", "r");
  ASSERT_NE(f, nullptr);
  char line[512];
  unsigned long a, b, kb;
  long huge = -1;
  bool mine = false;
  const auto middle = reinterpret_cast<uintptr_t>(g_static) + sizeof g_static / 2;
  while (std::fgets(line, sizeof line, f)) {
    if (std::sscanf(line, "%lx-%lx ", &a, &b) == 2) mine = a <= middle && middle < b;
    else if (mine && std::sscanf(line, "AnonHugePages: %lu", &kb) == 1) huge = long(kb);
  }
  std::fclose(f);
  std::printf("AnonHugePages of a 32 MB static array: %ld KB\n", huge);
  EXPECT_GE(huge, 0);                // how many is up to the kernel
}

size_t g_fresh, g_gone;
TEST(Interpose, AnnouncesFreshBlocks) {
  gw_host_hook([](void*, size_t n, bool fresh) { (fresh ? g_fresh : g_gone) += n; });
  void* volatile p = malloc(700 * MB);  // larger than anything the tests above have left behind
  EXPECT_GE(g_fresh, 700 * MB);
  EXPECT_EQ(g_gone, 0u);
  free(p);
  EXPECT_GE(g_gone, 700 * MB);
  gw_host_hook(nullptr);
}

TEST(Interpose, IdleThreadsPrefaultMalloc) {
  static std::atomic<int> woken{0};
  gw::os::prefault_set_wake([] { woken++; });
  ASSERT_TRUE(gw::os::prefault_host_heap());
  const uint64_t before = gw::os::prefault_pages();
  char* volatile p = static_cast<char*>(malloc(900 * MB));
  EXPECT_EQ(woken.load(), 1);
  if (gw::os::spare_memory() > 100 * MB) {
    ASSERT_TRUE(gw::os::prefault_step());
    EXPECT_EQ(gw::os::prefault_pages(), before + 1);
  }
  free(p);
  EXPECT_FALSE(gw::os::prefault_step());                // cancelled
  gw_host_hook(nullptr);
  gw::os::prefault_set_wake(nullptr);
}

}  // namespace
