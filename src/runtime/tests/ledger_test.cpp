// Versions, facts, shadows and watches, checked against real memory contents.
#include "runtime/ledger.h"

#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <vector>

#include "runtime/arena.h"
#include "runtime/pool.h"
#include "support/gw_test.h"

using namespace gw;

namespace {

rt::Ledger& ledger() { return rt::Ledger::get(); }

struct Buffer {
  explicit Buffer(size_t n, uint32_t flags = 0) : p(static_cast<char*>(rt::arena_alloc(n, flags | GW_MEM_ZERO))), bytes(n) {}
  ~Buffer() {
    ledger().note_free(all());
    rt::arena_free(p);
  }
  Range all() const { return {uintptr_t(p), uintptr_t(p) + bytes}; }
  Range part(size_t at, size_t n) const { return {uintptr_t(p) + at, uintptr_t(p) + at + n}; }
  char* p;
  size_t bytes;
};

// A shadow that holds a fill value.
struct FillShadow final : rt::Ledger::Shadow {
  FillShadow(Range range, char v) : r(range), value(v) {}
  Range range() const override { return r; }
  void materialise() override { std::memset(reinterpret_cast<void*>(r.lo), value, r.size()); materialised++; }
  Range r;
  char value;
  static inline int materialised = 0;
};
// Copies the old contents when it fires.
struct Snapshot final : rt::Ledger::Watch {
  explicit Snapshot(Range range) : r(range) {}
  void before_change(Range) override {
    fired++;
    old.assign(reinterpret_cast<const char*>(r.lo), r.size());
  }
  Range r;
  int fired = 0;
  std::string old;
};

TEST(Ledger, VersionsFollowEveryWrite) {
  const rt::Lead lead;
  Buffer b(1 << 20);
  const uint64_t fresh = ledger().version(b.all());
  EXPECT_NE(fresh, 0u);
  EXPECT_EQ(ledger().version(b.all()), fresh);
  ledger().note_write(b.part(200000, 4), false);
  EXPECT_NE(ledger().version(b.all()), fresh);
  EXPECT_EQ(ledger().version(b.part(0, 65536)), fresh);
  const uint64_t v = ledger().version(b.part(200000, 1));
  ledger().note_write(b.all(), true);
  EXPECT_NE(ledger().version(b.part(200000, 1)), v);
  EXPECT_NE(ledger().version(b.part(0, 1)), fresh);
  EXPECT_EQ(ledger().version({b.all().hi - 4, b.all().hi + 4}), 0u) << "reaches beyond the allocation";
}

TEST(Ledger, MemoryThatIsReusedHasANewVersion) {
  const rt::Lead lead;
  for (int i = 0; i < 100; i++) {
    uintptr_t lo;
    uint64_t v;
    {
      Buffer a(5000);
      lo = a.all().lo;
      ledger().note_write(a.all(), true);
      v = ledger().version(a.all());
    }
    Buffer b(5000);
    if (b.all().lo == lo) {
      EXPECT_NE(ledger().version(b.all()), v);
    }
  }
}

TEST(Ledger, HostWritesEndWithTheNextOperationOnThem) {
  const rt::Lead lead;
  Buffer b(1000);                    // one block, so that ranges and blocks are different things
  ledger().begin_host_write(b.part(500, 100));
  EXPECT_EQ(ledger().version(b.part(500, 100)), 0u);
  EXPECT_EQ(ledger().version(b.all()), 0u);
  EXPECT_NE(ledger().version(b.part(0, 100)), 0u);
  ledger().note_write(b.part(0, 100), false);
  EXPECT_EQ(ledger().version(b.part(500, 100)), 0u) << "that operation did not touch the range";
  ledger().materialise(b.part(550, 1));
  const uint64_t v = ledger().version(b.part(500, 100));
  EXPECT_NE(v, 0u);
  EXPECT_EQ(ledger().version(b.part(500, 100)), v);
}

TEST(Ledger, FactsDieWithTheirRange) {
  const rt::Lead lead;
  Buffer b(300000);
  static const uint32_t kind = rt::Ledger::new_kind("test.fact"), other = rt::Ledger::new_kind("test.other");
  EXPECT_NE(kind, other);
  const rt::Ledger::FactKey k{kind, b.part(100, 1000), 7};
  EXPECT_EQ(ledger().find(k), nullptr);
  auto value = std::make_shared<int>(42);
  const std::weak_ptr<int> alive = value;
  ledger().put(k, std::move(value), 100);
  EXPECT_FALSE(ledger().idle());
  ASSERT_NE(ledger().find(k), nullptr);
  EXPECT_EQ(*static_cast<const int*>(ledger().find(k).get()), 42);
  EXPECT_EQ(ledger().find({other, k.range, 7}), nullptr);
  EXPECT_EQ(ledger().find({kind, k.range, 8}), nullptr);
  ledger().note_write(b.part(0, 100), true);
  EXPECT_NE(ledger().find(k), nullptr) << "bytes next to the range";
  ledger().note_write(b.part(1099, 1), true);
  EXPECT_EQ(ledger().find(k), nullptr);
  EXPECT_TRUE(alive.expired());
  EXPECT_TRUE(ledger().idle());
}

TEST(Ledger, FactsStayInTheirBudget) {
  const rt::Lead lead;
  Buffer b(1 << 20);
  static const uint32_t kind = rt::Ledger::new_kind("test.big");
  for (uint64_t i = 0; i < 100; i++) ledger().put({kind, b.part(i * 100, 100), 0}, std::make_shared<int>(0), 100 << 20);
  EXPECT_LE(ledger().counters().facts_bytes, uint64_t(1) << 30);
  EXPECT_NE(ledger().find({kind, b.part(9900, 100), 0}), nullptr) << "the newest one is kept";
  EXPECT_EQ(ledger().find({kind, b.part(0, 100), 0}), nullptr) << "the oldest one is not";
}

TEST(Ledger, HostVisibleMemoryCarriesNothing) {
  const rt::Lead lead;
  static const uint32_t kind = rt::Ledger::new_kind("test.host");
  for (uint32_t flags : {uint32_t(GW_MEM_HOST), uint32_t(GW_MEM_MANAGED)}) {
    Buffer b(1000, flags);
    EXPECT_EQ(ledger().version(b.all()), 0u);
    ledger().put({kind, b.all(), 0}, std::make_shared<int>(1), 4);
    EXPECT_EQ(ledger().find({kind, b.all(), 0}), nullptr);
    ledger().set_shadow(std::make_shared<FillShadow>(b.all(), 9));
    EXPECT_EQ(b.p[999], 9) << "materialised at once";
    EXPECT_TRUE(ledger().idle());
  }
}

TEST(Ledger, ShadowsAreWrittenBackWhenNeeded) {
  const rt::Lead lead;
  Buffer b(1000);
  FillShadow::materialised = 0;
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(0, 500), 5));
  EXPECT_EQ(b.p[0], 0);
  EXPECT_NE(ledger().shadow(b.part(499, 1)), nullptr);
  EXPECT_EQ(ledger().shadow(b.part(500, 1)), nullptr);
  ledger().materialise(b.part(500, 500));
  EXPECT_EQ(b.p[0], 0);
  ledger().materialise(b.part(10, 1));
  EXPECT_EQ(b.p[499], 5);
  EXPECT_TRUE(ledger().idle());

  // Overwritten completely: never written back. In part: written back first.
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(0, 500), 6));
  ledger().note_write(b.all(), true);
  EXPECT_EQ(FillShadow::materialised, 1);
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(0, 500), 7));
  ledger().note_write(b.part(100, 10), true);
  EXPECT_EQ(b.p[50], 7);
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(0, 500), 8));
  ledger().note_write(b.all(), false);
  EXPECT_EQ(b.p[50], 8);
  // A newer shadow that covers only a part must not lose the rest of the older one.
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(0, 500), 9));
  ledger().set_shadow(std::make_shared<FillShadow>(b.part(100, 100), 10));
  ledger().materialise(b.all());
  EXPECT_EQ(b.p[50], 9);
  EXPECT_EQ(b.p[150], 10);
}

TEST(Ledger, WatchesSeeTheOldBytesOnce) {
  const rt::Lead lead;
  auto w = std::shared_ptr<Snapshot>();
  {
    Buffer b(1000);
    std::memset(b.p, 'a', 1000);
    w = std::make_shared<Snapshot>(b.part(100, 10));
    ledger().watch(w->r, w);
    ledger().note_write(b.part(0, 100), true);
    EXPECT_EQ(w->fired, 0);
    ledger().note_write(b.part(105, 1), true);
    std::memset(b.p, 'b', 1000);
    ledger().note_write(b.all(), true);
    EXPECT_EQ(w->fired, 1);
    EXPECT_EQ(w->old, std::string(10, 'a'));
    // The current value may still be in a shadow, also when the write that fires the watch covers it.
    ledger().set_shadow(std::make_shared<FillShadow>(b.all(), 'c'));
    w = std::make_shared<Snapshot>(b.part(0, 10));
    ledger().watch(w->r, w);
    ledger().note_write(b.all(), true);
    EXPECT_EQ(w->old, std::string(10, 'c'));
    w = std::make_shared<Snapshot>(b.part(0, 10));
    ledger().watch(w->r, w);
  }
  EXPECT_EQ(w->fired, 1) << "freeing the memory is a change";
  EXPECT_TRUE(ledger().idle());
}

// Random operations against a model of the memory. A fact stores the bytes it was made from, so a stale one is recognised by comparison; shadows hold real data.
TEST(Ledger, RandomOperationsNeverShowStaleKnowledge) {
  const rt::Lead lead;
  static const uint32_t kind = rt::Ledger::new_kind("test.copy");
  std::mt19937 rng(3);
  Buffer b(200000);
  std::string truth(b.bytes, '\0');
  std::vector<std::pair<Range, uint64_t>> seen;  // ranges with the version they had
  std::map<std::tuple<uintptr_t, uintptr_t, uint64_t>, std::string> contents;  // by range and version
  auto random_part = [&] {
    const size_t n = 1 + rng() % (rng() % 2 ? 300 : 100000), at = rng() % (b.bytes - n + 1);
    return b.part(at, n);
  };
  auto now = [&](Range r) { return truth.substr(r.lo - b.all().lo, r.size()); };
  for (int round = 0; round < 4000; round++) {
    const Range r = random_part();
    const char fill = char(rng());
    switch (rng() % 7) {
      case 0: case 1:                // an operation that overwrites r
        ledger().note_write(r, true);
        std::memset(reinterpret_cast<void*>(r.lo), fill, r.size());
        truth.replace(r.lo - b.all().lo, r.size(), r.size(), fill);
        break;
      case 2: {                      // one that announces r but changes a single byte
        ledger().note_write(r, false);
        *reinterpret_cast<char*>(r.lo) = fill;
        truth[r.lo - b.all().lo] = fill;
        break;
      }
      case 3:                        // one whose result stays in a shadow
        ledger().note_write(r, true);
        ledger().set_shadow(std::make_shared<FillShadow>(r, fill));
        truth.replace(r.lo - b.all().lo, r.size(), r.size(), fill);
        break;
      case 4:                        // a reader
        ledger().materialise(r);
        ASSERT_EQ(std::string(reinterpret_cast<const char*>(r.lo), r.size()), now(r)) << round;
        break;
      case 5:
        ledger().put({kind, r, 0}, std::make_shared<std::string>(now(r)), r.size());
        seen.push_back({r, ledger().version(r)});
        contents[{r.lo, r.hi, seen.back().second}] = now(r);
        break;
      case 6:
        if (ledger().idle()) ledger().note_unknown();
        break;
    }
    for (size_t i = seen.size() > 20 ? seen.size() - 20 : 0; i < seen.size(); i++) {
      const auto [range, version] = seen[i];
      if (const auto fact = ledger().find({kind, range, 0})) ASSERT_EQ(*static_cast<const std::string*>(fact.get()), now(range)) << round;
      if (version && ledger().version(range) == version) ASSERT_EQ((contents[{range.lo, range.hi, version}]), now(range)) << round;
    }
  }
}

}  // namespace
