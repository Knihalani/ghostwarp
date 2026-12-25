// chain_kernel.inc - the kernels of chain.h for the vectors VecF and VecD that the including file provides.
#include <utility>

#include "dense/chain.h"

namespace {
using namespace gw::dense;

// One step per product; everything else of the block kernel is the same for the three kinds of arithmetic.
template <class V, Arithmetic kKind> GW_INLINE typename V::Reg multiply_add(typename V::Reg a, typename V::Reg b, typename V::Reg c) {
  if constexpr (kKind == kMulAdd) return V::add(c, V::mul(a, b));
  else return V::fma(a, b, c);
}

// M rows by R registers. The last register of each row is masked to c.n columns.
template <class V, Arithmetic kKind, bool kPacked, int M, int R> void block(const ChainBlock& c) {
  using T = typename V::T;
  using Reg = typename V::Reg;
  constexpr int W = V::kWidth;
  const auto last = V::first(c.n - (R - 1) * W);
  const T* b = static_cast<const T*>(c.b);
  const int64_t a_row = kPacked ? 1 : c.a_row, a_step = kPacked ? V::kRows : c.a_step, b_step = kPacked ? 2 * W : c.b_step;
  // Every third row has a pointer; the two between are reached by scaled addressing. So 14 rows need only 5 pointers.
  const T* a[(M + 2) / 3];
  for (int i = 0; i < M; i += 3) a[i / 3] = static_cast<const T*>(c.a) + i * a_row;

  const auto load_row = [&](const void* base, int64_t row, int i, int r) __attribute__((always_inline)) {
    const T* p = static_cast<const T*>(base) + i * row + r * W;
    return r == R - 1 ? V::load(last, p) : V::load(p);
  };
  Reg acc[M][R];
#pragma clang loop unroll(full)
  for (int i = 0; i < M; i++) {
#pragma clang loop unroll(full)
    for (int r = 0; r < R; r++) acc[i][r] = kKind == kFmaSums || !c.from ? V::zero() : load_row(c.from, c.from_row, i, r);
  }

  const char* next = static_cast<const char*>(c.next);
  const void* sums = c.from;
  int64_t sums_row = c.from_row;
  int64_t left = c.steps;
  do {                                                        // once even for no steps: `to` receives `from`
    const int64_t run = kKind == kFmaSums && left > kSumLength ? kSumLength : left;
    for (int64_t k = 0; k < run; k++) {
      Reg y[R];
#pragma clang loop unroll(full)
      for (int r = 0; r < R; r++) y[r] = !kPacked && r == R - 1 ? V::load(last, b + r * W) : V::load(b + r * W);
      if constexpr (kPacked) {
        __builtin_prefetch(b + 2 * W + 768 / sizeof(T));
        if (sizeof(Reg) == 64) __builtin_prefetch(b + 3 * W + 768 / sizeof(T));
        if (next && k % 4 == 0) { __builtin_prefetch(next, 0, 2); next += 64; }
      }
#pragma clang loop unroll(full)
      for (int i = 0; i < M; i++) {
        const Reg x = V::set(a[i / 3][(i % 3) * a_row]);
#pragma clang loop unroll(full)
        for (int r = 0; r < R; r++) acc[i][r] = multiply_add<V, kKind>(x, y[r], acc[i][r]);
      }
#pragma clang loop unroll(full)
      for (int i = 0; i < M; i += 3) a[i / 3] += a_step;
      b += b_step;
    }
    left -= run;
#pragma clang loop unroll(full)
    for (int i = 0; i < M; i++) {
#pragma clang loop unroll(full)
      for (int r = 0; r < R; r++) {
        if constexpr (kKind == kFmaSums) {
          if (sums) acc[i][r] = V::add(load_row(sums, sums_row, i, r), acc[i][r]);
        }
        T* p = static_cast<T*>(c.to) + i * c.to_row + r * W;
        if (r == R - 1) V::store(last, p, acc[i][r]);
        else V::store(p, acc[i][r]);
        if constexpr (kKind == kFmaSums) acc[i][r] = V::zero();
      }
    }
    sums = c.to;
    sums_row = c.to_row;
  } while (left > 0);
}

using BlockFn = void (*)(const ChainBlock&);
template <class V, Arithmetic kKind> struct Blocks {
  BlockFn fn[2][V::kRows];                                    // [registers - 1][rows - 1]
  template <int... M> constexpr Blocks(std::integer_sequence<int, M...>) : fn{{block<V, kKind, false, M + 1, 1>...}, {block<V, kKind, false, M + 1, 2>...}} {}
};
template <class V, Arithmetic kKind> void direct_block(const ChainBlock& c) {
  static constexpr Blocks<V, kKind> table{std::make_integer_sequence<int, V::kRows>()};
  table.fn[c.n > V::kWidth][c.m - 1](c);
}
template <class V, Arithmetic kKind> void packed_block(const ChainBlock& c) {
  if (c.m == V::kRows && c.n > V::kWidth) return block<V, kKind, true, V::kRows, 2>(c);
  ChainBlock edge = c;
  edge.a_row = 1;
  edge.a_step = V::kRows;
  edge.b_step = 2 * V::kWidth;
  direct_block<V, kKind>(edge);
}

GW_INLINE float plain_fma(float a, float b, float c) { return __builtin_fmaf(a, b, c); }
GW_INLINE double plain_fma(double a, double b, double c) { return __builtin_fma(a, b, c); }

// ---- panels ---------------------------------------------------------------------------------------------------------------

template <class V> struct Writer {                            // one row of dst, `lanes` lanes starting at lane l
  using T = typename V::T;
  const PanelCopy& c;
  const bool plain = c.coef == 1 && !c.add;
  const typename V::Reg coef = V::set(T(c.coef));
  GW_INLINE void operator()(T* row, int64_t l, typename V::Reg v) const {
    const auto here = V::first(c.width - l);
    if (!plain) v = c.add ? V::fma(coef, v, V::load(here, row + l)) : V::mul(coef, v);
    V::store(here, row + l, v);
  }
};

template <class V> void copy_panel(const PanelCopy& c) {
  using T = typename V::T;
  constexpr int W = V::kWidth;
  const T* const src = static_cast<const T*>(c.src);
  T* const dst = static_cast<T*>(c.dst);
  const Writer<V> write{c};
  if (c.lane == 1) {
    for (int64_t k = 0; k < c.steps; k++) {
      const T* s = src + k * c.step;
      if (k + 8 < c.steps) for (int64_t l = 0; l < c.lanes; l += 64 / sizeof(T)) __builtin_prefetch(s + 8 * c.step + l);
      for (int64_t l = 0; l < c.width; l += W) write(dst + k * c.width, l, V::load(V::first(c.lanes - l), s + l));
    }
    return;
  }
  if (c.step == 1 && W > 1) {
    for (int64_t l = 0; l < c.width; l += W) {
      for (int64_t k = 0; k < c.steps; k += W) {
        const auto steps = V::first(c.steps - k);
        typename V::Reg r[W];
        for (int i = 0; i < W; i++) {
          if (l + i >= c.lanes) { r[i] = V::zero(); continue; }
          const T* s = src + (l + i) * c.lane + k;
          r[i] = V::load(steps, s);
          __builtin_prefetch(s + 512 / sizeof(T));
        }
        V::transpose(r);
        for (int64_t i = 0; i < W && k + i < c.steps; i++) write(dst + (k + i) * c.width, l, r[i]);
      }
    }
    return;
  }
  for (int64_t k = 0; k < c.steps; k++) {
    for (int64_t l = 0; l < c.width; l++) {
      const T x = l < c.lanes ? src[l * c.lane + k * c.step] : T(0);
      T* d = dst + k * c.width + l;
      if (write.plain) *d = x;
      else *d = c.add ? plain_fma(T(c.coef), x, *d) : T(c.coef) * x;
    }
  }
}

template <class V> void sum_block(const BlockSum& s) {
  for (int32_t i = 0; i < s.m; i++) {
    float* const c = s.c + i * s.c_row;
    const float* const block = s.block + i * 32;
#pragma clang loop unroll(full)
    for (int32_t j = 0; j < 32; j += V::kWidth) {
      const auto here = V::first(s.n - j);
      auto v = V::load(block + j);
      if (s.add) v = V::add(V::load(here, c + j), v);
      V::store(here, c + j, v);
    }
  }
}

template <class V, Arithmetic kKind> constexpr ChainKernel kernel() {
  return {V::kRows, 2 * V::kWidth, packed_block<V, kKind>, direct_block<V, kKind>};
}
constexpr ChainKernels all_kernels() {
  return {{kernel<VecF, kFma>(), kernel<VecF, kMulAdd>(), kernel<VecF, kFmaSums>()},
          {kernel<VecD, kFma>(), kernel<VecD, kMulAdd>(), kernel<VecD, kFmaSums>()},
          sum_block<VecF>, copy_panel<VecF>, copy_panel<VecD>};
}
}  // namespace
