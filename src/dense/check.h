// check.h - what the public functions verify about their operands.
#pragma once
#include <cstdint>

#include "dense/operand.h"

namespace gw::dense {

// The bytes of a strided matrix.
struct Footprint {
  uintptr_t begin = 0, end = 0;                      // of all elements; begin == end if there are none
  uint64_t period = 0, width = 0;                    // the bytes lie in [begin + n * period, begin + n * period + width). 0: no such structure known

  static Footprint of(const void* p, int64_t rows, int64_t cols, int64_t rs, int64_t cs, size_t element);
};
bool overlap(const Footprint& a, const Footprint& b);

// Two different elements of the matrix share memory, so that it cannot be written in parallel.
bool aliases_itself(int64_t rows, int64_t cols, int64_t rs, int64_t cs);

constexpr int64_t kMaxExtent = int64_t(1) << 31;     // so that products of two extents, in bytes, stay below 2^63
constexpr bool valid_extent(int64_t n) { return n >= 0 && n <= kMaxExtent; }

}  // namespace gw::dense
