// operand.h - the factors of a matrix product as the drivers read them.
#pragma once
#include <cstdint>

#include "ghostwarp/dense.h"

namespace gw::dense {

constexpr int64_t round_up(int64_t n, int64_t to) { return (n + to - 1) / to * to; }
constexpr int64_t divide_up(int64_t n, int64_t by) { return (n + by - 1) / by; }
constexpr size_t size_of(Dtype t) { constexpr uint8_t n[] = {4, 8, 2, 2, 4, 1, 1}; return n[uint8_t(t)]; }
constexpr bool is_integer(Dtype t) { return t == Dtype::S32 || t == Dtype::S8 || t == Dtype::U8; }

// A sum of matrices of one type.
struct Operand {
  SrcSum sum;
  Dtype type = Dtype::F32;

  bool plain() const { return sum.n == 1 && sum.t[0].coef == 1; }
  const Mat& mat() const { return sum.t[0].m; }
  Operand transposed() const {
    Operand o = *this;
    for (uint32_t t = 0; t < sum.n; t++) o.sum.t[t].m = {sum.t[t].m.p, sum.t[t].m.cs, sum.t[t].m.rs};
    return o;
  }
};
inline const void* element(const Mat& m, Dtype t, int64_t i, int64_t j) { return static_cast<const char*>(m.p) + (i * m.rs + j * m.cs) * int64_t(size_of(t)); }
inline void* element(const MatW& m, Dtype t, int64_t i, int64_t j) { return static_cast<char*>(m.p) + (i * m.rs + j * m.cs) * int64_t(size_of(t)); }

// dst(k, l) = x(lane0 + l, step0 + k) for l < lanes, k < steps, 0 for lanes <= l < width. dst has `width` elements per row.
// T = float reads F32, F16 and BF16 operands, T = double only F64.
template <class T> void read_panel(const Operand& x, int64_t lane0, int64_t lanes, int64_t step0, int64_t steps, int32_t width, T* dst);

// Rows of n numbers. BF16 and F16 to fp32 are exact; the opposite direction rounds to nearest even.
void widen(Dtype from, const void* src, int64_t n, float* dst);
void narrow(const float* src, int64_t n, Dtype to, void* dst);

}  // namespace gw::dense
