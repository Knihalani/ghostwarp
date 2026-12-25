#include "aot/cache.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>

#include "sample_image.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::aot;

namespace {

struct TempDir {
  TempDir() { char n[] = "/tmp/gw_cache_XXXXXX"; path = mkdtemp(n); }
  ~TempDir() { std::filesystem::remove_all(path); }
  std::string path;
};
const std::string& saxpy() {
  static const std::string s = [] { BuildOptions o; o.targets = {{Isa::Avx2}}; return gwt::image_of(gwt::kSaxpyIR, gwt::saxpy_info(), o); }();
  return s;
}
void run(const Image& image) {
  jit::Variant v;
  ASSERT_TRUE(image.load(0, &v));
  gwt::Saxpy s(3, 32);
  v.blocks(&s.launch, nullptr, 0, 3);
  s.expect_done();
}

}  // namespace

TEST(Pack, StoresAndFinds) {
  TempDir d;
  EXPECT_EQ(Pack::open(d.path, 1, false), nullptr);
  auto a = Pack::open(d.path, 1, true);
  ASSERT_TRUE(a);
  auto b = Pack::open(d.path, 1, true);  // another process, as far as the pack can tell
  ASSERT_TRUE(b);
  EXPECT_EQ(a->find(5), nullptr);
  ASSERT_TRUE(a->store(5, saxpy()));
  EXPECT_FALSE(a->store(5, saxpy()));
  ASSERT_TRUE(b->store(6, saxpy()));
  for (Pack* p : {a.get(), b.get()}) {
    EXPECT_EQ(p->keys(), (std::vector<uint64_t>{5, 6}));
    for (uint64_t k : {5, 6}) { auto i = p->find(k); ASSERT_TRUE(i); run(*i); EXPECT_EQ(i, p->find(k)); }
  }
  auto kept = Pack::open(d.path, 1, false)->find(6);  // images outlive the pack object
  ASSERT_TRUE(kept);
  run(*kept);
}

TEST(Pack, NotesReplaceEachOther) {
  TempDir d;
  auto p = Pack::open(d.path, 2, true);
  ASSERT_TRUE(p);
  std::string s;
  EXPECT_FALSE(p->find_note(1, &s));
  ASSERT_TRUE(p->store_note(1, "old"));
  ASSERT_TRUE(p->store_note(1, "new and longer"));
  ASSERT_TRUE(p->find_note(1, &s));
  EXPECT_EQ(s, "new and longer");
  EXPECT_EQ(p->find(1), nullptr);
}

TEST(Pack, DamagedEntriesAreMisses) {
  TempDir d;
  auto p = Pack::open(d.path, 3, true);
  ASSERT_TRUE(p->store(1, saxpy()));
  ASSERT_TRUE(p->store(2, saxpy()));
  std::string file;
  for (const auto& e : std::filesystem::directory_iterator(d.path)) file = e.path();
  FILE* f = std::fopen(file.c_str(), "r+");
  std::fseek(f, long(kPackDirectory) + 700, SEEK_SET);
  std::fputc(0x5A, f);
  std::fclose(f);
  auto q = Pack::open(d.path, 3, false);
  ASSERT_TRUE(q);
  EXPECT_EQ(q->find(1), nullptr);
  auto good = q->find(2);
  ASSERT_TRUE(good);
  run(*good);
  // A header that belongs to another key, a short file, and a file that others may write to are not used at all.
  std::filesystem::rename(file, d.path + "/0000000000000004.gwpack");
  EXPECT_EQ(Pack::open(d.path, 4, false), nullptr);
  std::filesystem::resize_file(d.path + "/0000000000000004.gwpack", 100);
  EXPECT_EQ(Pack::open(d.path, 4, false), nullptr);
}

TEST(Pack, ManyProcessesAppend) {
  TempDir d;
  saxpy();                           // compile before fork
  constexpr int kProcesses = 4, kEach = 12;
  for (int c = 0; c < kProcesses; c++) {
    if (fork() != 0) continue;
    auto p = Pack::open(d.path, 9, true);
    bool ok = p != nullptr;
    for (int i = 0; ok && i < kEach; i++) {
      p->store(1000, saxpy());       // everybody wants this one, one wins
      ok = p->store(uint64_t(c * 100 + i), saxpy()) && p->find(uint64_t(c * 100 + i)) != nullptr;
    }
    _exit(ok ? 0 : 1);
  }
  for (int c = 0; c < kProcesses; c++) { int status = 1; wait(&status); EXPECT_EQ(status, 0); }
  auto p = Pack::open(d.path, 9, false);
  ASSERT_TRUE(p);
  EXPECT_EQ(p->keys().size(), size_t(kProcesses * kEach + 1));
  for (uint64_t k : p->keys()) { auto i = p->find(k); ASSERT_TRUE(i); run(*i); }
}

TEST(Pack, FullPacksRefuse) {
  TempDir d;
  auto p = Pack::open(d.path, 10, true);
  size_t stored = 0;
  while (p->store_note(stored, "x")) stored++;
  EXPECT_EQ(stored, kPackEntries);
}

TEST(Pack, TrimRemovesTheOldest) {
  TempDir d;
  for (uint64_t k = 1; k <= 3; k++) {
    ASSERT_TRUE(Pack::open(d.path, k, true)->store(1, saxpy()));
    char name[64];
    std::snprintf(name, sizeof name, "%s/%016llx.gwpack", d.path.c_str(), static_cast<unsigned long long>(k));
    const timespec t[2] = {{time_t(1000 * k), 0}, {time_t(1000 * k), 0}};
    utimensat(AT_FDCWD, name, t, 0);
  }
  struct stat s;
  ASSERT_EQ(stat((d.path + "/0000000000000003.gwpack").c_str(), &s), 0);
  Pack::trim(d.path, uint64_t(s.st_blocks) * 512 + 100);
  EXPECT_EQ(Pack::open(d.path, 1, false), nullptr);
  EXPECT_EQ(Pack::open(d.path, 2, false), nullptr);
  EXPECT_NE(Pack::open(d.path, 3, false), nullptr);
}
