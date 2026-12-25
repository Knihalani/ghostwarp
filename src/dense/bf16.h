// bf16.h - blocks of a matrix product computed from operands that are sums of 1 to 3 bf16 numbers per element.
//
// The kernels exist for AMX and, with the same bits for one and two parts, for AVX-512 and plain C++. All of them compute what the tile instruction
// TDPBF16PS defines: denormals are zero on both sides, every group of 32 steps is summed in two chains from +0 (even and odd steps, fused), and the sum of the
// two is added to the accumulator.
#pragma once
#include <stdint.h>

namespace gw::dense {

constexpr int64_t kGroup = 32;               // steps per tile
constexpr int64_t kTiles = 2048;             // bytes of one part of one group of a panel of 32 lanes: two tiles of 1 KB

// Layout of a panel of 32 lanes, [group][part][half of the lanes]: tiles of 16 rows x 32 numbers.
//   of A: tile row = lane, tile columns = steps
//   of B: tile row = pair of steps, tile columns = lanes, both steps of a pair side by side
constexpr int64_t panel_bytes(int64_t steps, int parts) { return (steps + kGroup - 1) / kGroup * parts * kTiles; }

// Magnitudes in a panel, as fp32 bits without sign.
struct Magnitudes {
  uint32_t largest = 0;                      // of all elements. Infinities and NaNs count as larger than all numbers
  uint32_t weakest = 0x7fffffff;             // the smallest of the lanes' largest elements, lanes of zeros left out. 0x7fffffff: all zero
};

// Splits fp32 numbers into parts, each the previous remainder rounded to nearest even bf16. With two or more parts a finite number never becomes infinite.
struct SplitPanel {
  const float* src;                          // A: lane l, step k at src[l * line + k]. B: src[k * line + l]
  int64_t line, lanes, steps;                // lanes <= 32. Missing lanes and steps up to the end of the group become zeros
  int parts;
  void* dst;
  uint32_t* lane_largest;                    // [32], in/out: magnitudes of the lanes so far. Null: not wanted
};

struct Bf16Block {
  int64_t groups;
  const void *a, *b;
  float* out;                                // 32 x 32, 64-byte aligned: the sum over the groups
  const char* next_b; int64_t next_b_lines;  // memory to bring into L2 meanwhile, spread evenly
  const char* next_c; int64_t next_c_row;    // the 32 x 32 block of C that comes next (bytes per row), or null
};

struct Bf16Kernels {
  void (*split_a)(const SplitPanel&);
  void (*split_b)(const SplitPanel&);
  void (*block[3])(const Bf16Block&);        // by parts - 1. null: not available
};
extern const Bf16Kernels kBf16Generic, kBf16Avx512, kBf16Amx;
const Bf16Kernels& bf16_kernels();           // for isa()

// Order in which the products of parts are added up for each group. Three parts: first the small ones over all groups, then the large one, so that few
// additions happen at the magnitude of the result.
struct PartProduct { int a, b; };
constexpr PartProduct kTwoParts[3] = {{1, 0}, {0, 0}, {0, 1}};

}  // namespace gw::dense
