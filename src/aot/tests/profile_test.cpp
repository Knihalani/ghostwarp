#include "aot/profile.h"

#include <cstdlib>
#include <filesystem>
#include <thread>

#include "support/gw_test.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::aot;

namespace {
struct TempDir {
  TempDir() { char n[] = "/tmp/gw_prof_XXXXXX"; path = mkdtemp(n); }
  ~TempDir() { std::filesystem::remove_all(path); }
  std::string path;
};
void note(Profile& p, uint64_t kernel, gwt::Saxpy& s, uint64_t ns = 0) {
  const KernelInfo k = gwt::saxpy_info();
  uint64_t slots[8];
  load_slots(k, &s.params, {}, slots);
  p.note(kernel, k, s.launch, 0, slots, ns);
}
}  // namespace

TEST(Profile, RemembersWhatStaysTheSame) {
  TempDir d;
  EXPECT_EQ(Profile::open(d.path, 1, false), nullptr);
  {
    auto p = Profile::open(d.path, 1, true);
    ASSERT_TRUE(p);
    for (int i = 0; i < 10; i++) { gwt::Saxpy s(4, 32); s.params.a = float(i); note(*p, 77, s, 1000); }      // n, grid and block constant; pointers and a change
    for (int i = 0; i < 3; i++) { gwt::Saxpy s(uint32_t(4 + i), 64); note(*p, 77, s); }
  }
  auto p = Profile::open(d.path, 1, false);  // the next run
  ASSERT_TRUE(p);
  const auto r = p->records();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].launches, 10u);
  EXPECT_EQ(r[0].threads, 10u * 128);
  EXPECT_TRUE(worth_specialising(r[0]));
  EXPECT_FALSE(worth_specialising(r[1]));
  const Specialisation s = specialise(r[0], gwt::saxpy_info());
  EXPECT_EQ(s.grid, Dim3(4));
  EXPECT_EQ(s.block, Dim3(32));
  ASSERT_EQ(s.guards.size(), 1u);
  EXPECT_EQ(s.guards[0], (jit::Guard{jit::Guard::SlotEquals, 0, 0, 123, 0}));
  EXPECT_EQ(specialise(r[1], gwt::saxpy_info()).grid, Dim3(0, 0, 0));
}

TEST(Profile, ManyThreadsAndMoreKernelsThanRoom) {
  TempDir d;
  auto p = Profile::open(d.path, 2, true);
  ASSERT_TRUE(p);
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; t++) threads.emplace_back([&] {
    gwt::Saxpy s(4, 32);
    for (int i = 0; i < 20000; i++) note(*p, uint64_t(1 + i % 400), s);
  });
  for (auto& t : threads) t.join();
  const auto r = p->records();
  EXPECT_GT(r.size(), 200u);
  for (const LaunchRecord& x : r) { EXPECT_GE(x.kernel, 1u); EXPECT_LE(x.kernel, 400u); EXPECT_EQ(x.block[0], 32u); }
}
