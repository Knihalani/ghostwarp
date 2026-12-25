#include "dense/output.h"

#include <cmath>
#include <cstring>

namespace gw::dense {
namespace {

// Rows of C as T, whatever its type and strides are.
template <class T> void load_row(const MatW& c, Dtype type, int64_t i, int64_t j, int32_t n, T* row) {
  const auto* p = static_cast<const char*>(element(c, type, i, j));
  const int64_t step = c.cs * int64_t(size_of(type));
  if (type == Dtype::F16 || type == Dtype::BF16) {
    if constexpr (sizeof(T) == 4) {
      if (c.cs == 1) return widen(type, p, n, row);
      for (int32_t k = 0; k < n; k++) widen(type, p + k * step, 1, row + k);
    }
  } else if (c.cs == 1) {
    memcpy(row, p, size_t(n) * sizeof(T));
  } else {
    for (int32_t k = 0; k < n; k++) memcpy(row + k, p + k * step, sizeof(T));
  }
}

template <class T> void store_row(const MatW& c, Dtype type, int64_t i, int64_t j, int32_t n, const T* row) {
  auto* p = static_cast<char*>(element(c, type, i, j));
  const int64_t step = c.cs * int64_t(size_of(type));
  if (type == Dtype::F16 || type == Dtype::BF16) {
    if constexpr (sizeof(T) == 4) {
      if (c.cs == 1) return narrow(row, n, type, p);
      for (int32_t k = 0; k < n; k++) narrow(row + k, 1, type, p + k * step);
    }
  } else if (c.cs == 1) {
    memcpy(p, row, size_t(n) * sizeof(T));
  } else {
    for (int32_t k = 0; k < n; k++) memcpy(p + k * step, row + k, sizeof(T));
  }
}

float fused(float a, float b, float c) { return std::fmaf(a, b, c); }
double fused(double a, double b, double c) { return std::fma(a, b, c); }

// row = alpha * row + beta * old
template <class T> void combine(T* row, const T* old, int32_t n, T alpha, T beta, Rounding rounding) {
  if (rounding == Rounding::MUL_ADD) {
    for (int32_t k = 0; k < n; k++) row[k] = alpha * row[k] + beta * old[k];
  } else if (alpha == 1) {
    for (int32_t k = 0; k < n; k++) row[k] = fused(beta, old[k], row[k]);
  } else {
    for (int32_t k = 0; k < n; k++) row[k] = fused(alpha, row[k], beta * old[k]);
  }
}

}  // namespace

template <class T> void Output::start(T* block, int64_t i, int64_t j, int32_t m, int32_t n) const {
  for (int32_t r = 0; r < m; r++) {
    T* const row = block + r * kBlockRow;
    load_row(mat(), type, i + r, j, n, row);
    if (beta != 1) for (int32_t k = 0; k < n; k++) row[k] *= T(beta);
  }
}
template void Output::start(float*, int64_t, int64_t, int32_t, int32_t) const;
template void Output::start(double*, int64_t, int64_t, int32_t, int32_t) const;

template <class T> void Output::deliver(T* block, int64_t i, int64_t j, int32_t m, int32_t n, T keep, bool last) const {
  const bool to_epilogue = epilogue && last;
  for (uint32_t t = 0; t < targets.n; t++) {
    const MatW& c = targets.t[t].m;
    const T a = T(alpha) * T(targets.t[t].coef);
    T old[kBlockRow], result[kBlockRow];
    for (int32_t r = 0; r < m; r++) {
      T* row = block + r * kBlockRow;
      if (targets.n > 1) row = static_cast<T*>(memcpy(result, row, size_t(n) * sizeof(T)));   // the others need the product, too
      if (keep != 0) {
        load_row(c, type, i + r, j, n, old);
        combine(row, old, n, a, keep, rounding);
      } else if (a != 1) {
        for (int32_t k = 0; k < n; k++) row[k] *= a;
      }
      if (!to_epilogue) store_row(c, type, i + r, j, n, row);
    }
  }
  if constexpr (sizeof(T) == 4) {
    if (!to_epilogue || epilogue(epilogue_ctx, block, i, j, m, n)) return;
    for (int32_t r = 0; r < m; r++) store_row(mat(), type, i + r, j, n, block + r * kBlockRow);
  }
}
template void Output::deliver(float*, int64_t, int64_t, int32_t, int32_t, float, bool) const;
template void Output::deliver(double*, int64_t, int64_t, int32_t, int32_t, double, bool) const;

}  // namespace gw::dense
