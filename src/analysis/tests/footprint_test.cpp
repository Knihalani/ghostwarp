// Footprints against what random kernels really do, and hand-written cases whose answers are known.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "analysis/expr.h"
#include "analysis/summary.h"
#include "random_kernel.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::analysis;
using gwt::Observed;

namespace {

Range nowhere(uintptr_t) { return {}; }
std::vector<Range> allocations;  // for find_allocation
Range find_allocation(uintptr_t p) {
  for (const Range& r : allocations)
    if (r.lo <= p && p < r.hi) return r;
  return {};
}

bool covers(const std::vector<Range>& list, Range r) {
  return std::any_of(list.begin(), list.end(), [&](const Range& x) { return x.contains(r); });
}
Range window(const ConcreteAccess& a, const uint32_t (&thread)[6]) {
  int64_t at = 0;
  for (int d = 0; d < 3; d++) at += a.tid_stride[d] * thread[d] + a.block_stride[d] * thread[3 + d];
  return {a.base + uintptr_t(at + a.extra_lo), a.base + uintptr_t(at + a.extra_hi)};
}
bool inside(const Box3& box, const uint32_t (&thread)[6], const uint32_t* block) {
  for (int d = 0; d < 3; d++) {
    const uint32_t gid = thread[3 + d] * block[d] + thread[d];
    if (gid < box.lo[d] || gid >= box.hi[d]) return false;
  }
  return true;
}

// Is every observation covered by some access, both by its hull and by the bytes it gives to that very thread?
std::string missed(const ConcreteFootprint& f, const std::vector<Observed>& seen, const uint32_t* block) {
  for (const Observed& o : seen) {
    const Range bytes{o.address, o.address + o.size};
    bool found = false;
    for (const ConcreteAccess& a : f.accesses)
      found = found || (a.mode == o.mode && a.hull.contains(bytes) && inside(a.guard, o.thread, block) && (!a.affine || window(a, o.thread).contains(bytes)));
    const bool merged = (o.mode == Mode::Write || covers(f.reads, bytes)) && (o.mode == Mode::Read || covers(f.writes, bytes));
    if (!found || !merged) {
      char text[200];
      std::snprintf(text, sizeof text, "%s of %u bytes at %#zx by tid (%u,%u) ctaid (%u,%u) is %s", o.mode == Mode::Read ? "read" : o.mode == Mode::Write ? "write" : "atomic", o.size,
                    size_t(o.address), o.thread[0], o.thread[1], o.thread[3], o.thread[4], found ? "missing in the merged ranges" : "covered by no access");
      return text;
    }
  }
  return {};
}
// Exact accesses: every thread inside the guard touches every byte of its window.
std::string overclaimed(const ConcreteFootprint& f, const std::vector<Observed>& seen, const uint32_t* grid, const uint32_t* block, int* exact) {
  std::map<std::array<uint32_t, 6>, std::vector<const Observed*>> by_thread;
  for (const Observed& o : seen) by_thread[std::to_array(o.thread)].push_back(&o);
  for (const ConcreteAccess& a : f.accesses) {
    if (!a.exact) continue;
    ++*exact;
    uint32_t t[6];
    for (t[5] = 0; t[5] < grid[2]; t[5]++) for (t[4] = 0; t[4] < grid[1]; t[4]++) for (t[3] = 0; t[3] < grid[0]; t[3]++)
      for (t[2] = 0; t[2] < block[2]; t[2]++) for (t[1] = 0; t[1] < block[1]; t[1]++) for (t[0] = 0; t[0] < block[0]; t[0]++) {
        if (!inside(a.guard, t, block)) continue;
        std::vector<Range> touched;
        for (const Observed* o : by_thread[std::to_array(t)])
          if (o->mode == a.mode) touched.push_back({o->address, o->address + o->size});
        std::sort(touched.begin(), touched.end(), [](const Range& x, const Range& y) { return x.lo < y.lo; });
        const Range w = window(a, t);
        uintptr_t at = w.lo;
        for (const Range& r : touched)
          if (r.lo <= at) at = std::max(at, r.hi);
        if (at < w.hi) return "an exact access claims bytes that its thread does not touch";
      }
  }
  return {};
}
// Brute force: does some thread touch bytes that another one writes?
bool threads_interfere(const std::vector<Observed>& seen) {
  struct Byte { std::array<uint32_t, 6> thread; bool several = false, written = false, all_commute = true; int op = -1; };
  std::map<uintptr_t, Byte> bytes;
  for (const Observed& o : seen)
    for (uintptr_t p = o.address; p < o.address + o.size; p++) {
      const auto [it, fresh] = bytes.try_emplace(p);
      Byte& b = it->second;
      if (fresh) b.thread = std::to_array(o.thread);
      else b.several |= b.thread != std::to_array(o.thread);
      b.written |= o.mode != Mode::Read;
      b.all_commute &= o.mode == Mode::Atomic && o.commutes && (b.op < 0 || b.op == o.op);
      b.op = o.op;
    }
  return std::any_of(bytes.begin(), bytes.end(), [](const auto& x) { return x.second.several && x.second.written && !x.second.all_commute; });
}
bool really_conflict(const std::vector<Observed>& a, const std::vector<Observed>& b) {
  std::map<uintptr_t, std::array<int, 2>> bytes;  // of a: 1 read, 2 written; op if commuting atomics only, else -1
  for (const Observed& o : a)
    for (uintptr_t p = o.address; p < o.address + o.size; p++) {
      const int op = o.mode == Mode::Atomic && o.commutes ? o.op : -1;
      const auto [it, fresh] = bytes.try_emplace(p, std::array<int, 2>{0, op});
      it->second[0] |= o.mode == Mode::Read ? 1 : 2;
      if (it->second[1] != op) it->second[1] = -1;
    }
  for (const Observed& o : b)
    for (uintptr_t p = o.address; p < o.address + o.size; p++) {
      const auto it = bytes.find(p);
      if (it == bytes.end() || (o.mode == Mode::Read && it->second[0] == 1)) continue;
      if (o.mode == Mode::Atomic && o.commutes && it->second[1] == o.op) continue;
      return true;
    }
  return false;
}

struct Launch {
  gwt::RandomParams params{};
  GwLaunch record;
  void shape(uint32_t gx, uint32_t gy, uint32_t bx, uint32_t by) {
    record.params = &params;
    record.grid[0] = gx; record.grid[1] = gy; record.block[0] = bx; record.block[1] = by;
    record.nblocks = uint64_t(gx) * gy;
    record.threads_per_block = bx * by;
  }
};

bool same(const ConcreteFootprint& f, const ConcreteFootprint& g) {
  if (f.known != g.known || f.order_free != g.order_free || f.reads != g.reads || f.writes != g.writes || f.accesses.size() != g.accesses.size()) return false;
  for (size_t i = 0; i < f.accesses.size(); i++) {
    const ConcreteAccess &a = f.accesses[i], &b = g.accesses[i];
    if (a.base != b.base || !std::equal(a.tid_stride, a.tid_stride + 3, b.tid_stride) || !std::equal(a.block_stride, a.block_stride + 3, b.block_stride) || a.extra_lo != b.extra_lo ||
        a.extra_hi != b.extra_hi || !(a.guard == b.guard) || a.hull != b.hull || a.slot != b.slot || a.global != b.global || a.mode != b.mode || a.op != b.op ||
        a.commutes != b.commutes || a.affine != b.affine || a.gid_affine != b.gid_affine || a.exact != b.exact)
      return false;
  }
  return true;
}
// Results of earlier launches are remembered: a plan that has seen others must say the same as a new one.
bool remembers_correctly(const KernelSummary& s, const KernelInfo& info, const FootprintPlan& used, Dim3 bound, Dim3 grid, Dim3 block, std::vector<uint64_t> slots, uint64_t salt) {
  const auto agree = [&](Dim3 now) {
    const auto fresh = bind(s.footprint, s.cost, info, bound, block, 0);
    const LaunchValues values{slots.data(), {}, now};
    ConcreteFootprint f, g;
    concretise(used, values, nowhere, &f);
    concretise(*fresh, values, nowhere, &g);
    Range w[2][16];
    const int n = write_hulls(used, values, nowhere, w[0], 16), m = write_hulls(*fresh, values, nowhere, w[1], 16);
    return same(f, g) && n == m && (n <= 0 || std::equal(w[0], w[0] + n, w[1]));
  };
  bool ok = agree(grid);
  slots[salt % 3] += 4096;                         // another buffer
  ok = ok && agree(grid);
  slots[3 + salt % 4] ^= 1;                        // another number
  ok = ok && agree(grid);
  if (!bound.x) ok = ok && agree(Dim3(grid.x + 1, grid.y, 1));
  return ok && agree(grid);
}

struct Tally { double bounded = 0; int kernels = 0, launches = 0, strayed = 0, known = 0, accesses = 0, affine = 0, exact = 0, free = 0, independent = 0, apart = 0, disjoint = 0; };

void check_kernel(uint64_t seed, Tally* tally) {
  llvm::LLVMContext ctx;
  const auto m = gwt::random_kernel(seed, ctx);
  const KernelInfo info = gwt::random_kernel_info();
  const KernelSummary s = summarise(*m->getFunction("kernel"), info);
  const auto describe = [&] {
    std::string text = "seed " + std::to_string(seed) + "\n" + gwt::print(*m);
    for (const Access& a : s.footprint.accesses)
      text += std::string(a.mode == Mode::Read ? "read " : a.mode == Mode::Write ? "write " : "atomic ") + std::to_string(a.width) + " at s" + std::to_string(a.slot) + " + " +
              to_string(a.offset, &info) + " if " + to_string(a.guard, &info) + "\n";
    return text;
  };
  tally->kernels++;
  // Part of the accesses whose offset does not depend on loaded data: only those can be affine.
  const auto& accesses = s.footprint.accesses;
  const double bounded = accesses.empty() ? 0 : double(std::count_if(accesses.begin(), accesses.end(), [](const Access& a) { return !has_unknown(a.offset); })) / double(accesses.size());
  std::mt19937_64 rng(seed * 77 + 5);
  const auto pick = [&](int n) { return int(rng() % uint64_t(n)); };
  gwt::Watcher watcher(*m);
  std::vector<Observed> seen, last_seen;
  ConcreteFootprint last;
  for (int round = 0; round < 4; round++) {
    Launch l;
    // Buffers far apart, or close to each other, or the same one.
    l.params.a = 0x100000000000;
    l.params.b = pick(4) ? 0x200000000000 : l.params.a + uint64_t(4 * pick(200));
    l.params.c = pick(4) ? 0x300000000000 : pick(2) ? l.params.a : l.params.b + 64;
    const auto small = [&] { return pick(12) - (pick(4) ? 0 : 5); };
    l.params.n = pick(12) ? small() : pick(2) ? INT32_MAX - pick(3) : INT32_MIN + pick(3);
    l.params.m = pick(12) ? small() : INT32_MAX - pick(3);
    l.params.w = pick(8) ? small() : pick(2) ? int64_t(rng()) : INT64_MAX - pick(2);
    l.params.u = pick(12) ? uint32_t(pick(12)) : 0u - uint32_t(pick(5));
    l.shape(uint32_t(1 + pick(4)), uint32_t(pick(3) ? 1 : 1 + pick(3)), uint32_t(1 + pick(5)), uint32_t(pick(3) ? 1 : 1 + pick(3)));
    if (!watcher.run(l.record, &seen)) continue;
    tally->launches++;

    // Once with buffers of unknown size, once with allocations that hold just what was touched.
    for (const bool allocated : {false, true}) {
      allocations.clear();
      if (allocated)
        for (const uint64_t root : {l.params.a, l.params.b, l.params.c}) {
          Range r{root - 64, root + 64};
          for (const Observed& o : seen)
            if (o.address - root + (1ull << 40) < (2ull << 40)) r = {std::min(r.lo, o.address), std::max<uintptr_t>(r.hi, o.address + o.size)};
          allocations.push_back(r);
        }
      // A pointer never leaves the allocation it was made from, says footprint.h. A launch that breaks this rule, by an index that wraps around the address space, proves
      // nothing here; without allocations it is checked all the same.
      if (allocated && std::any_of(seen.begin(), seen.end(), [](const Observed& o) { return !find_allocation(o.address).contains({o.address, o.address + o.size}); })) {
        tally->strayed++;
        continue;
      }
      const FindAllocation find = allocated ? find_allocation : nowhere;
      const Dim3 grid(l.record.grid[0], l.record.grid[1], 1), block(l.record.block[0], l.record.block[1], 1);
      std::vector<uint64_t> slots(info.slots.size());
      load_slots(info, &l.params, {}, slots.data());
      ConcreteFootprint f;
      for (const Dim3 bound : {grid, Dim3(0, 0, 0)}) {
        const auto plan = bind(s.footprint, s.cost, info, bound, block, 0);
        const LaunchValues values{slots.data(), {}, grid};
        concretise(*plan, values, find, &f);
        Range writes[16];
        const int n = write_hulls(*plan, values, find, writes, 16);
        if (!allocated) ASSERT_TRUE(remembers_correctly(s, info, *plan, bound, grid, block, slots, seed + uint64_t(round))) << describe();
        if (!f.known) continue;
        std::string wrong = missed(f, seen, l.record.block);
        int exact = 0;
        if (wrong.empty()) wrong = overclaimed(f, seen, l.record.grid, l.record.block, &exact);
        const bool interfere = threads_interfere(seen);
        if (wrong.empty() && f.order_free && interfere) wrong = "order_free, but threads touch each other's writes";
        if (wrong.empty() && n >= 0 && (size_t(n) != f.writes.size() || !std::equal(writes, writes + n, f.writes.begin()))) wrong = "write_hulls and concretise disagree";
        if (wrong.empty() && n < 0 && f.writes.size() <= 16) wrong = "write_hulls gives up without need";
        if (!wrong.empty()) {
          FAIL() << wrong << "\ngrid " << grid.x << "x" << grid.y << " block " << block.x << "x" << block.y << " n " << l.params.n << " m " << l.params.m << " w " << l.params.w << " u " << l.params.u
                 << (allocated ? " allocated" : "") << (bound.x ? "" : " open grid") << "\n" << describe();
        }
        if (bound.x && !allocated) {
          tally->known++;
          const auto performed = std::count_if(f.accesses.begin(), f.accesses.end(), [](const ConcreteAccess& a) { return a.hull.size() != 0; });  // by some thread
          tally->accesses += int(performed);
          tally->bounded += bounded * double(performed);
          tally->exact += exact;
          for (const ConcreteAccess& a : f.accesses) tally->affine += a.affine;
          tally->independent += !interfere;
          tally->free += f.order_free;
          if (round > 0 && last.known) {
            const bool apart = !really_conflict(last_seen, seen);
            tally->apart += apart;
            tally->disjoint += !conflict(last, f);
            ASSERT_TRUE(apart || conflict(last, f)) << "conflict() misses a dependence\n" << describe();
            ASSERT_EQ(conflict(last, f), conflict(f, last));
          }
          last = f;
          last_seen = seen;
        }
      }
    }
  }
  std::vector<int64_t> code, again;
  encode(s, &code);
  const int64_t* p = code.data();
  KernelSummary t;
  ASSERT_TRUE(decode(&p, code.data() + code.size(), &t));
  encode(t, &again);
  ASSERT_EQ(code, again);
}

}  // namespace

TEST(Footprint, CoversWhatRandomKernelsTouch) {
  // ANALYSIS_FUZZ_SEED and ANALYSIS_FUZZ_COUNT are for longer runs by hand.
  const char *first = std::getenv("ANALYSIS_FUZZ_SEED"), *count = std::getenv("ANALYSIS_FUZZ_COUNT");
  const uint64_t begin = first ? std::strtoull(first, nullptr, 0) : 1, n = count ? std::strtoull(count, nullptr, 0) : 300;
  Tally t;
  for (uint64_t seed = begin; seed < begin + n && !HasFatalFailure(); seed++) check_kernel(seed, &t);
  std::printf("%d kernels, %d launches (%d leave their allocation): %d known; of %d accesses about %.0f do not depend on data, %d are affine, %d exact; threads independent in %d, proven in %d; %d pairs of launches apart, proven %d\n", t.kernels, t.launches, t.strayed, t.known,
              t.accesses, t.bounded, t.affine, t.exact, t.independent, t.free, t.apart, t.disjoint);
  // An analysis that always says "unknown" would pass everything above.
  if (n >= 300) {
    EXPECT_LT(t.strayed, t.launches / 4);
    EXPECT_GT(t.known, t.launches / 2);
    EXPECT_GT(t.affine, t.bounded * 3 / 4);
    EXPECT_GT(t.exact, t.accesses / 5);
    EXPECT_GT(t.free, t.independent / 5);
    EXPECT_GT(t.disjoint, t.apart / 4);
  }
}
