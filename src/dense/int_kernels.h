// int_kernels.h - blocks of integer matrix products, exact modulo 2^32.
#pragma once
#include <stdint.h>

namespace gw::dense {

constexpr int64_t kIntGroup = 64;            // steps per group; panels hold whole groups of 32 lanes, padded with zeros

// Copies 32 lanes into the layout of the kernels. Element (lane l, step k) is at src + l * lane + k * step, strides in elements.
struct IntPanel {
  const void* src;
  int64_t lane, step, lanes, steps;
  void* dst;
};

struct IntBlock {
  int64_t groups;
  const void *a, *b;
  int32_t* out;                              // 32 x 32, 64-byte aligned
  const char* next_b; int64_t next_b_lines;  // memory to bring into L2 meanwhile
  const char* next_c; int64_t next_c_row;    // bytes; next_c may be null
};

// c(i, j) = block(i, j) + (add ? c(i, j) : 0). The block has 32 numbers per row.
struct IntSum {
  int32_t* c; int64_t c_row;
  const int32_t* block;
  int32_t m, n;
  bool add;
};

enum ByteTypes { kS8S8, kU8U8, kU8S8, kByteTypes };   // of A and of B

struct IntKernels {
  int64_t byte_group;                        // bytes of a group of a panel of 8-bit numbers
  void (*pack_a8[2])(const IntPanel&);       // [is signed]
  void (*pack_b8[2])(const IntPanel&);
  void (*block8[kByteTypes])(const IntBlock&);
  void (*pack_a32)(const IntPanel&);         // 32-bit numbers: 8 KB per group on every machine
  void (*pack_b32)(const IntPanel&);
  void (*block32)(const IntBlock&);
  void (*sum_block)(const IntSum&);
};
constexpr int64_t kWordGroup = 8192;
extern const IntKernels kIntGeneric, kIntAvx512, kIntAmx;   // null in the last two: that of the previous one serves as well
const IntKernels& int_kernels();                            // for isa(), without null

}  // namespace gw::dense
