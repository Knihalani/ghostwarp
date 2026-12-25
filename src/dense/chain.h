// chain.h - fp32 and fp64 blocks of a matrix product computed with ordinary multiply-adds, one accumulator per element of C.
//
// Interface between the drivers, which are baseline code, and the kernels, which exist once per instruction set (chain_*.cpp from chain_kernel.inc).
#pragma once
#include <stdint.h>

namespace gw::dense {

enum Arithmetic {
  kFma,          // c = fma(a, b, c), k ascending
  kMulAdd,       // c = c + a * b with two roundings, k ascending
  kFmaSums,      // fma chains of kSumLength steps from +0, added to c one after the other: less rounding error than one long chain
  kArithmetics
};
// The longest chain whose results were no worse than those of OpenBLAS's sgemm, maximum and mean, on every distribution tried (design/dense.md 3.5).
constexpr int64_t kSumLength = 96;

// to(i, j) = from(i, j) + a(i, 0..steps) * b(0..steps, j) for i < m <= mr, j < n <= nr. Strides in elements.
struct ChainBlock {
  int64_t steps;
  int32_t m, n;
  const void* a;                       // packed: [steps][mr]
  const void* b;                       // packed: [steps][nr]
  int64_t a_row, a_step, b_step;       // only for `direct`: a(i, k) at a + i * a_row + k * a_step, b(k, j) at b + k * b_step + j
  const void* from; int64_t from_row;  // null: +0
  void* to; int64_t to_row;
  const void* next;                    // memory to bring into L2 meanwhile, 64 bytes per 4 steps; or null
};

// Copies a panel into [steps][width]: dst(k, l) = coef * src(l, k), or dst(k, l) += coef * src(l, k). Lanes beyond `lanes` become 0 (or stay).
struct PanelCopy {
  const void* src;
  int64_t lane, step;                  // strides of src in elements
  int64_t lanes, steps;
  int32_t width;                       // at most 64
  void* dst;
  float coef;
  bool add;
};

struct ChainKernel {
  int32_t mr, nr;
  void (*packed)(const ChainBlock&);
  void (*direct)(const ChainBlock&);   // reads the operands where they are. Touches nothing beyond them
};

// c(i, j) = block(i, j) + (add ? c(i, j) : 0). The block has 32 numbers per row.
struct BlockSum {
  float* c; int64_t c_row;
  const float* block;
  int32_t m, n;                        // at most 32
  bool add;
};

struct ChainKernels {
  ChainKernel f32[kArithmetics], f64[kArithmetics];
  void (*sum_block)(const BlockSum&);
  void (*copy_f32)(const PanelCopy&);
  void (*copy_f64)(const PanelCopy&);
};
extern const ChainKernels kChainGeneric, kChainAvx2, kChainAvx512;
const ChainKernels& chain_kernels();   // for isa()

}  // namespace gw::dense
