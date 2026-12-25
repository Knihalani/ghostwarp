// Tiles through time against brute force: random stencils, random schedules, tiles of a phase interleaved at random.
#include <gtest/gtest.h>

#include <random>

#include "planner/distance.h"
#include "timetile/slopes.h"
#include "timetile/trapezoids.h"

using namespace gw;
using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using analysis::Mode;

namespace {

constexpr uintptr_t kBase = 0x100000;        // addresses are only compared, never used
constexpr size_t kArrayBytes = 1 << 16;

// A launch that writes cell g of array `to` and reads cells g + offset of `from`, as far as the box `inside` admits.
struct Stencil {
  int from, to;
  std::vector<std::array<int, 3>> offsets;
  Box3 inside;
};

struct Space {
  uint32_t n[3];
  size_t cells() const { return size_t(n[0]) * n[1] * n[2]; }
  size_t at(int64_t x, int64_t y, int64_t z) const { return size_t((z * n[1] + y) * n[0] + x); }
};

ConcreteFootprint footprint(const Stencil& s, const Space& n) {
  ConcreteFootprint fp;
  fp.known = fp.order_free = true;
  auto add = [&](int array, std::array<int, 3> o, Mode mode) {
    ConcreteAccess a;
    a.tid_stride[0] = 4;
    a.tid_stride[1] = 4 * int64_t(n.n[0]);
    a.tid_stride[2] = 4 * int64_t(n.n[0]) * n.n[1];
    a.base = kBase + size_t(array) * kArrayBytes + uintptr_t(o[0] * a.tid_stride[0] + o[1] * a.tid_stride[1] + o[2] * a.tid_stride[2]);
    a.extra_hi = 4;
    a.guard = s.inside;
    a.mode = mode;
    a.affine = a.gid_affine = a.exact = true;
    a.hull = planner::touched_by(a, s.inside);
    (mode == Mode::Read ? fp.reads : fp.writes).push_back(a.hull);
    fp.accesses.push_back(a);
  };
  for (auto o : s.offsets) add(s.from, o, Mode::Read);
  add(s.to, {0, 0, 0}, Mode::Write);
  return fp;
}

using Memory = std::vector<std::vector<uint32_t>>;
void run(const Stencil& s, const Space& n, const Box3& box, Memory* m) {
  for (uint32_t z = std::max(box.lo[2], s.inside.lo[2]); z < std::min(box.hi[2], s.inside.hi[2]); z++) {
    for (uint32_t y = std::max(box.lo[1], s.inside.lo[1]); y < std::min(box.hi[1], s.inside.hi[1]); y++) {
      for (uint32_t x = std::max(box.lo[0], s.inside.lo[0]); x < std::min(box.hi[0], s.inside.hi[0]); x++) {
        uint32_t v = 17;
        for (auto o : s.offsets) v = v * 31 + (*m)[size_t(s.from)][n.at(int64_t(x) + o[0], int64_t(y) + o[1], int64_t(z) + o[2])];
        (*m)[size_t(s.to)][n.at(x, y, z)] = v;
      }
    }
  }
}

Memory fresh_memory(const Space& n, int arrays, std::mt19937& rng) {
  Memory m(size_t(arrays), std::vector<uint32_t>(n.cells()));
  for (auto& a : m) for (auto& c : a) c = uint32_t(rng());
  return m;
}

}  // namespace

TEST(Distance, AgreesWithBruteForce) {
  std::mt19937 rng(5);
  int bounded = 0;
  for (int round = 0; round < 4000; round++) {
    ConcreteAccess a, b;
    const int64_t strides[] = {0, 1, 4, 8, 12, 24, 28, 60, -4, -24};
    for (int k = 0; k < 3; k++) {
      a.tid_stride[k] = b.tid_stride[k] = strides[rng() % 10];
      if (rng() % 16 == 0) b.tid_stride[k] = strides[rng() % 10];
      for (ConcreteAccess* x : {&a, &b}) {
        x->guard.lo[k] = rng() % 3;
        x->guard.hi[k] = x->guard.lo[k] + 1 + rng() % 5;
      }
    }
    a.base = kBase;
    b.base = kBase + rng() % 200 - 100;
    a.extra_hi = 1 + rng() % 8;
    b.extra_hi = 1 + rng() % 8;
    b.extra_lo = -int64_t(rng() % 4);
    a.affine = a.gid_affine = b.affine = b.gid_affine = true;
    a.hull = planner::touched_by(a, a.guard);
    b.hull = planner::touched_by(b, b.guard);
    const planner::DistanceBox got = planner::distance_between(a, b);
    auto each = [](const Box3& g, auto&& fn) {
      for (uint32_t z = g.lo[2]; z < g.hi[2]; z++) for (uint32_t y = g.lo[1]; y < g.hi[1]; y++) for (uint32_t x = g.lo[0]; x < g.hi[0]; x++) fn(Box3{{x, y, z}, {x + 1, y + 1, z + 1}});
    };
    each(a.guard, [&](const Box3& p) {
      each(b.guard, [&](const Box3& q) {
        if (!planner::touched_by(a, p).overlaps(planner::touched_by(b, q))) return;
        ASSERT_NE(got.status, planner::DistanceBox::None) << "round " << round;
        if (got.status != planner::DistanceBox::Bounded) return;
        bounded++;
        for (int k = 0; k < 3; k++) {
          const int64_t d = int64_t(q.lo[k]) - p.lo[k];
          ASSERT_LE(got.lo[k], d) << "round " << round << " axis " << k;
          ASSERT_GE(got.hi[k], d) << "round " << round << " axis " << k;
        }
      });
    });
    ASSERT_FALSE(HasFatalFailure());
  }
  EXPECT_GT(bounded, 1000);
}

TEST(TimeTiles, ComputeWhatTheLaunchesComputeInOrder) {
  std::mt19937 rng(1);
  int tiled = 0;
  for (int round = 0; round < 400; round++) {
    Space n;
    const int axes = 1 + int(rng() % 3);
    for (int k = 0; k < 3; k++) n.n[k] = k < axes ? 12 + rng() % (axes == 1 ? 600 : axes == 2 ? 60 : 14) : 1;
    const int arrays = 2 + int(rng() % 3), launches = 2 + int(rng() % 12);
    std::vector<Stencil> program;
    for (int k = 0; k < launches; k++) {
      Stencil s;
      s.from = int(rng()) & 1 ? k % 2 : int(rng() % uint32_t(arrays));
      do s.to = int(rng() % uint32_t(arrays)); while (s.to == s.from);
      std::array<int, 3> lo{0, 0, 0}, hi{0, 0, 0};
      for (uint32_t i = 0, count = 1 + rng() % 5; i < count; i++) {
        std::array<int, 3> o{0, 0, 0};
        for (int a = 0; a < axes; a++) o[size_t(a)] = int(rng() % 5) - 2;
        for (size_t a = 0; a < 3; a++) lo[a] = std::min(lo[a], o[a]), hi[a] = std::max(hi[a], o[a]);
        s.offsets.push_back(o);
      }
      for (size_t a = 0; a < 3; a++) {
        s.inside.lo[a] = uint32_t(-lo[a]);
        s.inside.hi[a] = n.n[a] - uint32_t(hi[a]);
      }
      program.push_back(s);
    }
    std::vector<ConcreteFootprint> fps;
    for (const Stencil& s : program) fps.push_back(footprint(s, n));
    std::vector<const ConcreteFootprint*> pointers;
    for (const ConcreteFootprint& fp : fps) pointers.push_back(&fp);
    const timetile::Slopes slopes = timetile::slopes_of(pointers);
    ASSERT_TRUE(slopes.ok) << slopes.why;
    const timetile::Schedule s = timetile::make_schedule(slopes, n.n, 8, 2000 + rng() % 40000, 1 + rng() % 4);
    if (s.split < 0) continue;
    ASSERT_GE(s.launches, 2u);
    tiled += s.tiles > 1;

    Memory want = fresh_memory(n, arrays, rng), got = want;
    const Box3 all{{0, 0, 0}, {n.n[0], n.n[1], n.n[2]}};
    for (uint32_t k = 0; k < s.launches; k++) run(program[k], n, all, &want);
    std::vector<uint32_t> times(s.launches * n.cells());
    for (bool inverted : {false, true}) {
      // The parts of all tiles of a phase, shuffled together without changing the order inside a tile.
      std::vector<std::vector<std::pair<uint32_t, Box3>>> parts(s.tiles - inverted);
      for (uint32_t t = 0; t < parts.size(); t++) timetile::for_parts(s, slopes, t, inverted, [&](uint32_t k, const Box3& b) { parts[t].push_back({k, b}); });
      std::vector<size_t> next(parts.size());
      size_t left = 0;
      for (const auto& p : parts) left += p.size();
      while (left) {
        const size_t t = rng() % parts.size();
        if (next[t] == parts[t].size()) continue;
        const auto& [k, box] = parts[t][next[t]++];
        run(program[k], n, box, &got);
        for (uint32_t z = box.lo[2]; z < box.hi[2]; z++) for (uint32_t y = box.lo[1]; y < box.hi[1]; y++) for (uint32_t x = box.lo[0]; x < box.hi[0]; x++) times[k * n.cells() + n.at(x, y, z)]++;
        left--;
      }
    }
    ASSERT_TRUE(std::all_of(times.begin(), times.end(), [](uint32_t c) { return c == 1; })) << "round " << round;
    ASSERT_EQ(got, want) << "round " << round;
  }
  EXPECT_GT(tiled, 100);
}
