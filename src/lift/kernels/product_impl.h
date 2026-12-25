// The algorithm of product.h for vectors of kVectorBytes; included by one file per instruction set. Everything has internal linkage.
#include <immintrin.h>
#include <string.h>

#include "lift/kernels/product.h"

namespace gw::lift {
namespace {

#define GW_INLINE inline __attribute__((always_inline))

template <class T> struct Bits;
template <> struct Bits<float> { typedef int32_t Type; };
template <> struct Bits<double> { typedef int64_t Type; };
template <> struct Bits<int32_t> { typedef int32_t Type; };

template <class T> struct Simd {
  typedef T V __attribute__((vector_size(kVectorBytes)));
  typedef T U __attribute__((vector_size(kVectorBytes), aligned(1), may_alias));
  typedef typename Bits<T>::Type I __attribute__((vector_size(kVectorBytes)));
  static constexpr int kLanes = kVectorBytes / int(sizeof(T));
};

template <class T>
GW_INLINE typename Simd<T>::V broadcast(T x) {
  typename Simd<T>::V v;
  for (int i = 0; i < Simd<T>::kLanes; i++) v[i] = x;
  return v;
}
template <class T, Semiring S>
GW_INLINE typename Simd<T>::V step(typename Simd<T>::V a, typename Simd<T>::V b, typename Simd<T>::V c) {
  typedef typename Simd<T>::I I;
  if constexpr (S == Semiring::Fused && !__is_integral(T)) return __builtin_elementwise_fma(a, b, c);
  else if constexpr (S == Semiring::Fused || S == Semiring::Rounded) return c + a * b;
  else {
    const auto s = a + b;
    if constexpr (S == Semiring::MinPlusX || (S == Semiring::MinPlus && __is_integral(T))) return s < c ? s : c;
    else if constexpr (S == Semiring::MaxPlusX || (S == Semiring::MaxPlus && __is_integral(T))) return s > c ? s : c;
    else if constexpr (S == Semiring::MinPlusC) return c < s ? c : s;
    else if constexpr (S == Semiring::MaxPlusC) return c > s ? c : s;
    else {  // PTX minimum and maximum: a NaN loses, and -0 < +0
      const auto best = S == Semiring::MinPlus ? (s < c ? s : c) : (s > c ? s : c);  // right unless c is NaN or both are zero
      const auto number = c == c ? best : s;
      const auto tie = S == Semiring::MinPlus ? (typename Simd<T>::V)((I)s | (I)c) : (typename Simd<T>::V)((I)s & (I)c);
      return s == c ? tie : number;
    }
  }
}

constexpr int kRows = kVectorBytes == 64 ? 14 : 6;  // of a micro panel; two vectors of columns. Fills the register file
constexpr int kDepth = 384;                         // steps per block

// m rows of C, two vectors wide, in place.
template <class T, Semiring S, int m>
__attribute__((noinline)) void micro(int64_t K, const T* a, const T* b, char* C, int64_t rs) {
  using X = Simd<T>;
  typename X::V c[m][2];
#pragma clang loop unroll(full)
  for (int i = 0; i < m; i++) {
    c[i][0] = *reinterpret_cast<const typename X::U*>(C + i * rs);
    c[i][1] = *reinterpret_cast<const typename X::U*>(C + i * rs + kVectorBytes);
  }
  for (int64_t k = 0; k < K; k++) {
    const typename X::V b0 = *reinterpret_cast<const typename X::U*>(b), b1 = *reinterpret_cast<const typename X::U*>(b + X::kLanes);
    __builtin_prefetch(b + 32 * X::kLanes);
#pragma clang loop unroll(full)
    for (int i = 0; i < m; i++) {
      const typename X::V x = broadcast<T>(a[i]);
      c[i][0] = step<T, S>(x, b0, c[i][0]);
      c[i][1] = step<T, S>(x, b1, c[i][1]);
    }
    a += kRows, b += 2 * X::kLanes;
  }
#pragma clang loop unroll(full)
  for (int i = 0; i < m; i++) {
    *reinterpret_cast<typename X::U*>(C + i * rs) = c[i][0];
    *reinterpret_cast<typename X::U*>(C + i * rs + kVectorBytes) = c[i][1];
  }
}
template <class T, Semiring S, int m = kRows>
GW_INLINE void micro_rows(int rows, int64_t K, const T* a, const T* b, char* C, int64_t rs) {
  if constexpr (m > 0) {
    if (rows == m) return micro<T, S, m>(K, a, b, C, rs);
    micro_rows<T, S, m - 1>(rows, K, a, b, C, rs);
  }
}

template <class T, class From>
GW_INLINE void pack_as(const char* p, int64_t outer, int64_t inner, int n, int width, int64_t depth, T* out) {
  for (int64_t k = 0; k < depth; k++, out += width) {
    const char* row = p + k * outer;
    if (inner == int64_t(sizeof(From)) && n == width) {
      for (int i = 0; i < width; i++) { From v; memcpy(&v, row + i * int64_t(sizeof(From)), sizeof(From)); out[i] = T(v); }
      continue;
    }
    for (int i = 0; i < n; i++) { From v; memcpy(&v, row + i * inner, sizeof(From)); out[i] = T(v); }
    for (int i = n; i < width; i++) out[i] = T(0);
  }
}
// depth steps of n rows (or columns) of an operand, `width` values per step; missing ones are 0.
template <class T>
void pack(const Matrix& m, int64_t at, int64_t outer, int64_t inner, int n, int width, int64_t depth, T* out) {
  const char* p = m.p + at;
  if constexpr (__is_same(T, float)) return pack_as<T, float>(p, outer, inner, n, width, depth, out);
  if constexpr (__is_same(T, double))
    return m.type == Element::F64 ? pack_as<T, double>(p, outer, inner, n, width, depth, out) : pack_as<T, float>(p, outer, inner, n, width, depth, out);
  if constexpr (__is_same(T, int32_t)) switch (m.type) {
      case Element::I8: return pack_as<T, int8_t>(p, outer, inner, n, width, depth, out);
      case Element::U8: return pack_as<T, uint8_t>(p, outer, inner, n, width, depth, out);
      case Element::I16: return pack_as<T, int16_t>(p, outer, inner, n, width, depth, out);
      case Element::U16: return pack_as<T, uint16_t>(p, outer, inner, n, width, depth, out);
      default: return pack_as<T, int32_t>(p, outer, inner, n, width, depth, out);
    }
}

template <class T>
GW_INLINE T start_of(const Product& p) {
  if constexpr (__is_same(T, float)) return p.start.f32;
  else if constexpr (__is_same(T, double)) return p.start.f64;
  else return p.start.i32;
}
template <class T, Semiring S>
void product(const Product& p, int64_t first, int64_t last, void* workspace) {
  constexpr int kColumns = 2 * Simd<T>::kLanes;
  const int64_t rows = last - first;
  T* const packed_a = static_cast<T*>(workspace);
  T* const packed_b = packed_a + (kProductRows + kRows) * kDepth;
  T* const block = packed_b + kColumns * kDepth;  // kRows x kColumns, when C has other strides or fewer columns
  const auto cell = [&](int64_t i, int64_t j) { return p.C.p + i * p.C.rs + j * p.C.cs; };
  if (!p.keep) {
    const T start = start_of<T>(p);
    for (int64_t i = first; i < last; i++)
      for (int64_t j = 0; j < p.N; j++) memcpy(cell(i, j), &start, sizeof(T));
  }
  for (int64_t k = 0; k < p.K; k += kDepth) {
    const int64_t depth = p.K - k < kDepth ? p.K - k : kDepth;
    for (int64_t i = 0; i < rows; i += kRows) {
      T* a = packed_a + i * depth;
      pack<T>(p.A, (first + i) * p.A.rs + k * p.A.cs, p.A.cs, p.A.rs, int(rows - i < kRows ? rows - i : kRows), kRows, depth, a);
      if (p.negate)
        for (int64_t q = 0; q < kRows * depth; q++) a[q] = -a[q];
    }
    for (int64_t j = 0; j < p.N; j += kColumns) {
      const int n = int(p.N - j < kColumns ? p.N - j : kColumns);
      pack<T>(p.B, k * p.B.rs + j * p.B.cs, p.B.rs, p.B.cs, n, kColumns, depth, packed_b);
      const bool direct = n == kColumns && p.C.cs == int64_t(sizeof(T));
      for (int64_t i = 0; i < rows; i += kRows) {
        const int m = int(rows - i < kRows ? rows - i : kRows);
        const T* a = packed_a + i * depth;
        if (direct) {
          micro_rows<T, S>(m, depth, a, packed_b, cell(first + i, j), p.C.rs);
          continue;
        }
        for (int r = 0; r < m; r++)
          for (int c = 0; c < kColumns; c++)
            if (c < n) memcpy(block + r * kColumns + c, cell(first + i + r, j + c), sizeof(T));
            else block[r * kColumns + c] = T(0);
        micro_rows<T, S>(m, depth, a, packed_b, reinterpret_cast<char*>(block), kColumns * int64_t(sizeof(T)));
        for (int r = 0; r < m; r++)
          for (int c = 0; c < n; c++) memcpy(cell(first + i + r, j + c), block + r * kColumns + c, sizeof(T));
      }
    }
  }
}
template <class T>
void product_as(const Product& p, int64_t first, int64_t last, void* w) {
  if constexpr (__is_integral(T)) {
    if (p.op == Semiring::MinPlus) return product<T, Semiring::MinPlus>(p, first, last, w);
    if (p.op == Semiring::MaxPlus) return product<T, Semiring::MaxPlus>(p, first, last, w);
    return product<T, Semiring::Rounded>(p, first, last, w);
  } else switch (p.op) {
      case Semiring::Fused: return product<T, Semiring::Fused>(p, first, last, w);
      case Semiring::Rounded: return product<T, Semiring::Rounded>(p, first, last, w);
      case Semiring::MinPlus: return product<T, Semiring::MinPlus>(p, first, last, w);
      case Semiring::MaxPlus: return product<T, Semiring::MaxPlus>(p, first, last, w);
      case Semiring::MinPlusX: return product<T, Semiring::MinPlusX>(p, first, last, w);
      case Semiring::MinPlusC: return product<T, Semiring::MinPlusC>(p, first, last, w);
      case Semiring::MaxPlusX: return product<T, Semiring::MaxPlusX>(p, first, last, w);
      case Semiring::MaxPlusC: return product<T, Semiring::MaxPlusC>(p, first, last, w);
    }
}
void product_any(const Product& p, int64_t first, int64_t last, void* w) {
  switch (p.C.type) {
    case Element::F64: return product_as<double>(p, first, last, w);
    case Element::I32: return product_as<int32_t>(p, first, last, w);
    default: return product_as<float>(p, first, last, w);
  }
}
// Packed A, packed B, and one block, for 8-byte elements.
static_assert(size_t(kProductRows + kRows) * kDepth * 8 + 2 * kVectorBytes * kDepth + kRows * 2 * kVectorBytes <= kProductWorkspace);

}  // namespace
}  // namespace gw::lift
