// tiles_test.cpp - how the iteration space of a loop of launches is cut.
#include <gtest/gtest.h>

#include "planner/tiles.h"

using namespace gw;
using planner::cut_tiles;
using planner::Tiles;

namespace {

// Elements of 4 bytes in rows of `width`; `around`: bytes that a thread may touch before and behind its own element.
analysis::ConcreteAccess image(int64_t width, int64_t around = 0) {
  analysis::ConcreteAccess a;
  a.base = 1ull << 32;
  a.tid_stride[0] = a.block_stride[0] = 4;
  a.tid_stride[1] = a.block_stride[1] = 4 * width;
  a.extra_lo = -around;
  a.extra_hi = around + 4;
  a.affine = a.gid_affine = true;
  a.hull = {1, ~uintptr_t(0)};
  return a;
}
constexpr bool kAnywhere[3] = {true, true, true};

}  // namespace

TEST(Tiles, WholeRowsIfTheyAreShortAndPiecesOtherwise) {
  const uint32_t narrow[3] = {256, 4096, 1}, wide[3] = {8192, 8192, 1};
  const analysis::ConcreteAccess a = image(256), b = image(8192);
  const Tiles rows = cut_tiles(narrow, kAnywhere, {&a, 1});
  EXPECT_EQ(rows.step[0], 256u);
  EXPECT_EQ(rows.step[1], 8u);
  const Tiles pieces = cut_tiles(wide, kAnywhere, {&b, 1});
  EXPECT_EQ(pieces.step[0], 2048u);
  EXPECT_EQ(pieces.step[1], 1u);
}

// A filter that clamps its coordinates may touch the whole image from every pixel, as far as the footprint tells. No tile makes that smaller, and an image of 8000 by
// 7499 was once cut into 60 million tiles of one thread.
TEST(Tiles, UselessCutsAreNotMade) {
  const uint32_t full[3] = {8000, 7520, 1};
  const analysis::ConcreteAccess in = image(8000, 4 * 8000 * 7520), out = image(8000);
  const analysis::ConcreteAccess both[2] = {in, out};
  EXPECT_EQ(cut_tiles(full, kAnywhere, both).size(), 1u);
}

TEST(Tiles, NoTinyTiles) {
  // Every thread owns 1 KiB.
  analysis::ConcreteAccess a = image(1 << 20);
  a.tid_stride[0] = a.block_stride[0] = 1024;
  a.extra_hi = 1024;
  const uint32_t full[3] = {1 << 20, 1, 1};
  const Tiles t = cut_tiles(full, kAnywhere, {&a, 1});
  EXPECT_TRUE(t.size() == 1 || t.threads() >= 64) << t.threads();
}
