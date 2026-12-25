#include "aot/host.h"

#include <sched.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "support/gw_test.h"

using namespace gw;
using namespace gw::aot;

namespace {
struct HostFile {
  HostFile() { char n[] = "/tmp/gw_host_XXXXXX"; dir = mkdtemp(n); path = dir + "/host"; set_host_file(path); }
  ~HostFile() { set_host_file(""); std::filesystem::remove_all(dir); }
  std::string dir, path;
};
}  // namespace

TEST(Host, RemembersDetection) {
  HostFile f;
  CpuCaps c;
  EXPECT_FALSE(recall_host(&c));
  remember_host(cpu());
  ASSERT_TRUE(recall_host(&c));
  EXPECT_EQ(c.best, cpu().best);
  EXPECT_EQ(c.name, cpu().name);
  EXPECT_EQ(c.tsc_ghz, cpu().tsc_ghz);
  EXPECT_EQ(c.slots, cpu().slots);
  EXPECT_EQ(c.quota, cpu().quota);
  EXPECT_TRUE(c.l1d == cpu().l1d && c.l2 == cpu().l2 && c.l3 == cpu().l3 && c.cores == cpu().cores && c.smt == cpu().smt && c.physical_cores == cpu().physical_cores);
  EXPECT_TRUE(c.avx512_fp16 == cpu().avx512_fp16 && c.avx512_bf16 == cpu().avx512_bf16 && c.fast_gather == cpu().fast_gather);
}

TEST(Host, OtherCircumstancesAreAMiss) {
  HostFile f;
  cpu_set_t before, one;
  ASSERT_EQ(sched_getaffinity(0, sizeof before, &before), 0);
  if (CPU_COUNT(&before) < 2) GTEST_SKIP();
  remember_host(cpu());
  CPU_ZERO(&one);
  for (int i = 0; i < CPU_SETSIZE; i++) if (CPU_ISSET(i, &before)) { CPU_SET(i, &one); break; }
  ASSERT_EQ(sched_setaffinity(0, sizeof one, &one), 0);
  CpuCaps c;
  EXPECT_FALSE(recall_host(&c));
  remember_host(cpu());              // both situations are kept
  EXPECT_TRUE(recall_host(&c));
  ASSERT_EQ(sched_setaffinity(0, sizeof before, &before), 0);
  EXPECT_TRUE(recall_host(&c));
}

TEST(Host, DamageAndForeignFilesAreAMiss) {
  HostFile f;
  remember_host(cpu());
  CpuCaps c;
  for (int at = 0; at < 256; at += 5) {
    remember_host(cpu());
    ASSERT_TRUE(recall_host(&c));
    std::fstream s(f.path, std::ios::in | std::ios::out | std::ios::binary);
    s.seekg(at);
    const char b = char(s.get());
    s.seekp(at);
    s.put(char(b ^ 0x10));
    s.close();
    EXPECT_FALSE(recall_host(&c)) << at;
  }
  remember_host(cpu());
  ASSERT_EQ(chmod(f.path.c_str(), 0666), 0);  // anybody could have written this
  EXPECT_FALSE(recall_host(&c));
  ASSERT_EQ(chmod(f.path.c_str(), 0600), 0);
  EXPECT_TRUE(recall_host(&c));
  std::filesystem::rename(f.path, f.path + "2");
  ASSERT_EQ(symlink((f.path + "2").c_str(), f.path.c_str()), 0);
  EXPECT_FALSE(recall_host(&c));
}

TEST(Host, KernelKnowsTheTscFrequency) {
  const double ghz = kernel_tsc_ghz();
  if (ghz == 0) GTEST_SKIP() << "no perf events here";
  EXPECT_NEAR(ghz, cpu().tsc_ghz, 0.01 * ghz);
}
