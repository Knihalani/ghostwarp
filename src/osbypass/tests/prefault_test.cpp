#include "osbypass/prefault.h"
#include "osbypass/fresh.h"

#include <gtest/gtest.h>
#include <sys/mman.h>

#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

using namespace gw::os;

namespace {

constexpr size_t MB = 1u << 20;

TEST(Prefault, PopulatesWholePagesWithoutChangingThem) {
  EXPECT_GT(spare_memory(), 64 * MB);
  EXPECT_FALSE(prefault_step());
  char* m = static_cast<char*>(mmap(nullptr, 34 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  char* p = reinterpret_cast<char*>((uintptr_t(m) + 2 * MB - 1) & ~(2 * MB - 1));
  madvise(p, 32 * MB, MADV_HUGEPAGE);
  p[5 * MB] = 42;
  const uint64_t before = prefault_pages();
  prefault_request(p, 32 * MB);
  EXPECT_FALSE(prefault_pending()) << "nobody has said that there are idle threads";
  static std::atomic<int> woken{0};
  prefault_set_wake([] { woken++; });
  prefault_request(p + 1, 32 * MB);                    // only the 15 pages that lie inside
  EXPECT_EQ(woken, 1);
  EXPECT_TRUE(prefault_pending());
  std::atomic<int> steps{0};
  std::vector<std::thread> t;
  for (int k = 0; k < 3; k++) t.emplace_back([&] { while (prefault_step()) steps++; });
  for (auto& x : t) x.join();
  if (prefault_pages() == before) GTEST_SKIP() << "no MADV_POPULATE_WRITE";
  EXPECT_EQ(steps, 15);
  std::vector<unsigned char> in(32 * MB / 4096);
  ASSERT_EQ(mincore(p, 32 * MB, in.data()), 0);
  for (size_t i = 2 * MB / 4096; i < 32 * MB / 4096; i++) ASSERT_TRUE(in[i] & 1) << i;
  EXPECT_EQ(p[5 * MB], 42);
  EXPECT_EQ(p[31 * MB], 0);
  munmap(m, 34 * MB);
  prefault_set_wake(nullptr);
}

TEST(Prefault, SurvivesMemoryThatIsGone) {
  prefault_set_wake([] {});
  char* m = static_cast<char*>(mmap(nullptr, 32 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  prefault_request(m, 32 * MB);
  munmap(m, 32 * MB);
  while (prefault_step()) {}
  m = static_cast<char*>(mmap(nullptr, 32 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  prefault_request(m, 32 * MB);
  prefault_cancel(m + 20 * MB, MB);
  EXPECT_FALSE(prefault_step());
  for (int i = 0; i < 100; i++) prefault_request(m, 32 * MB);  // more than there are slots
  while (prefault_step()) {}
  munmap(m, 32 * MB);
  prefault_set_wake(nullptr);
}

TEST(Fresh, KnowsUntouchedMemory) {
  for (const bool huge : {false, true}) {
    char* m = static_cast<char*>(mmap(nullptr, 32 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    madvise(m, 32 * MB, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
    EXPECT_TRUE(reads_as_zero(m, 32 * MB));
    m[20 * MB + 5] = 1;
    EXPECT_FALSE(reads_as_zero(m, 32 * MB));
    EXPECT_FALSE(reads_as_zero(m + 20 * MB, 1));
    EXPECT_FALSE(reads_as_zero(m + 20 * MB - 1, 2));
    EXPECT_TRUE(reads_as_zero(m, 17 * MB));
    EXPECT_TRUE(reads_as_zero(m + 23 * MB, 9 * MB));
    for (size_t i = 0; i < 17 * MB; i += 4096) ASSERT_EQ(m[i], 0);
    madvise(m, 32 * MB, MADV_DONTNEED);
    EXPECT_TRUE(reads_as_zero(m, 32 * MB));
    munmap(m, 32 * MB);
  }
}

}  // namespace
