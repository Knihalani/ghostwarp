// output.h - how finished blocks reach C.
#pragma once
#include <cstdint>

#include "dense/operand.h"

namespace gw::dense {

constexpr int64_t kBlockRow = 32;      // elements per row of a block in the hands of an epilogue

// C_t = epilogue(coef_t * alpha * product + beta * C_t) for each target t. Roundings, for the exact contract, where alpha is not 1 only if the source has
// such a factor (FMA is what nvcc makes of the expression, fusing the first product it finds):
//   Rounding::FMA       alpha == 1: fma(beta, C, product)     else: fma(alpha, product, beta * C)
//   Rounding::MUL_ADD   alpha * product + beta * C
struct Output {
  DstSum targets;
  Dtype type = Dtype::F32;
  double alpha = 1, beta = 0;
  Rounding rounding = Rounding::FMA;
  EpilogueFn epilogue = nullptr;
  void* epilogue_ctx = nullptr;

  const MatW& mat() const { return targets.t[0].m; }
  // Rows of C are contiguous, so kernels may read and write it directly.
  bool natural() const { return targets.n == 1 && targets.t[0].coef == 1 && mat().cs == 1; }
  // block = beta * C, for sums that start there.
  template <class T> void start(T* block, int64_t i, int64_t j, int32_t m, int32_t n) const;
  // C_t = coef_t * alpha * block + keep * C_t for rows i .. i + m and columns j .. j + n, followed by the epilogue if this was the `last` contribution.
  // The block has kBlockRow elements per row and is used as workspace. T is float for fp32 and 16-bit outputs, double for fp64.
  template <class T> void deliver(T* block, int64_t i, int64_t j, int32_t m, int32_t n, T keep, bool last) const;
};

}  // namespace gw::dense
