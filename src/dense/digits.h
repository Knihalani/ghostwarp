// digits.h - fp32 products out of exact int8 products on AMX.
//
// Within a chunk of 256 steps every lane (row of A, column of B) has one scale, and each number is rounded to a multiple of largest / 0x7f7f7d, that is to 24 bits
// of fixed point, written as d0 * 2^16 + d1 * 2^8 + d2 with digits in [-128, 127]. The tiles add up the six products of digits d_p * d_q with p + q <= 2 without
// any rounding, fp64 numbers add up the chunks, and one rounding to fp32 ends a block. The kernel is that of src/asmkern (gemm_i8x6).
//
// Fixed point is as accurate as fp32 for lanes whose numbers are of similar size and not for the others. DigitNote says which kind a panel is.
#pragma once
#include <stdint.h>

namespace gw::dense {

constexpr int64_t kDigitChunk = 256;                      // steps with one scale per lane. Shorter chunks are filled up with zeros
constexpr int64_t kDigitChunkBytes = 3 * 32 * kDigitChunk;
constexpr int64_t kMostChunks = 6;                        // in a panel

// A chunk of a panel. A: step k of lane l is group[k / 64][l * line + k % 64]. B: group[k / 64][k % 64 * line + l]. Reads only the lanes and steps that exist.
struct DigitChunk {
  const float* group[4];
  int64_t line, lanes, steps;                             // at most 32 and kDigitChunk
  void* dst;                                              // kDigitChunkBytes, layout of kernel_abi.h. B: the halves of 16 lanes one after the other
};
struct ChunkScales {
  uint32_t largest[32];                                   // magnitude as fp32 bits. Infinities and NaNs count as larger than all numbers
  double unit[32];                                        // number = digits * unit / 2^8; 0 for lanes of zeros
  float squares[32];                                      // sum of (number / (unit / 2^8))^2
};
// The digits of lanes with infinities, NaNs or nothing above 2^-100 are of no use.
constexpr uint32_t kSmallestForDigits = 0x0d800000;       // 2^-100
constexpr bool digits_possible(uint32_t largest) { return largest == 0 || (largest >= kSmallestForDigits && largest < 0x7f800000); }

struct DigitNote {
  double unit[kMostChunks][32];
  // For the worst lane, with M_c the largest number of chunk c and |x| the norm of the lane over the panel: max over c of M_c^2 / |x|^2 and the sum over c of it.
  double peak, spread;
  bool possible;
};

struct DigitBlock {
  const char *a, *b;
  const DigitNote *note_a, *note_b;
  int64_t chunks;
  float* out;                                             // 32 x 32
  const char* next_b; int64_t next_b_lines;               // memory to bring into L2 meanwhile
  const char* next_c; int64_t next_c_row;                 // the 32 rows of C that come next (bytes per row), or null
};

struct DigitKernels {
  void (*pack_a)(const DigitChunk&, ChunkScales*);
  void (*pack_b)(const DigitChunk&, ChunkScales*);
  void (*block)(const DigitBlock&);
};
extern const DigitKernels kDigitsAmx;                     // needs isa() == Isa::Amx and the tile configuration of the library

}  // namespace gw::dense
