// fft_kernels.inl - see fft_kernels.h. Compiled once per instruction set; the including file defines GW_FFT32 and GW_FFT64, the names of the tables. Vectors are always 64
// bytes long, so results do not depend on the instruction set.

#pragma clang diagnostic ignored "-Wpsabi"  // all functions with vector arguments are inlined
#define GW_INLINE static inline __attribute__((always_inline))

namespace gw::prim {
namespace {

template <class T> using Vec = T __attribute__((vector_size(64)));
template <class T> inline constexpr int L = kFftLanes<T>;

template <class T> GW_INLINE Vec<T> load_vector(const T* p) { Vec<T> v; __builtin_memcpy(&v, p, 64); return v; }
template <class T> GW_INLINE void store_vector(T* p, Vec<T> v) { __builtin_memcpy(p, &v, 64); }
GW_INLINE Vec<float> multiply_add(Vec<float> a, Vec<float> b, Vec<float> c) { return __builtin_elementwise_fma(a, b, c); }
GW_INLINE Vec<double> multiply_add(Vec<double> a, Vec<double> b, Vec<double> c) { return __builtin_elementwise_fma(a, b, c); }

// One Column, or any vector of complex numbers.
template <class T> struct Complex { Vec<T> re, im; };
template <class T> GW_INLINE Complex<T> operator+(Complex<T> a, Complex<T> b) { return {a.re + b.re, a.im + b.im}; }
template <class T> GW_INLINE Complex<T> operator-(Complex<T> a, Complex<T> b) { return {a.re - b.re, a.im - b.im}; }
template <class T> GW_INLINE Complex<T> scale(Complex<T> a, T s) { return {a.re * s, a.im * s}; }
template <class T> GW_INLINE Complex<T> add_scaled(Complex<T> a, Complex<T> b, T s) {  // a + s b
  const Vec<T> v = Vec<T>{} + s;
  return {multiply_add(b.re, v, a.re), multiply_add(b.im, v, a.im)};
}
template <class T> GW_INLINE Complex<T> times_minus_i(Complex<T> a) { return {a.im, -a.re}; }
template <class T> GW_INLINE Complex<T> multiply(Complex<T> a, Complex<T> w) {
  return {multiply_add(a.re, w.re, -(a.im * w.im)), multiply_add(a.re, w.im, a.im * w.re)};
}
template <class T> GW_INLINE Complex<T> multiply(Complex<T> a, const T* w) { return multiply(a, Complex<T>{Vec<T>{} + w[0], Vec<T>{} + w[1]}); }
template <class T> GW_INLINE Complex<T> load_column(const T* p) { return {load_vector(p), load_vector(p + L<T>)}; }
template <class T> GW_INLINE void store_column(T* p, Complex<T> c) { store_vector(p, c.re), store_vector(p + L<T>, c.im); }

// ---- butterflies: a[0..r) becomes its discrete Fourier transform --------------------------------------------------------------------------------------------------------

template <class T> GW_INLINE void butterfly2(Complex<T>& a, Complex<T>& b) {
  const Complex<T> s = a + b;
  b = a - b;
  a = s;
}
// Odd radices, from the symmetry of the roots: a[k] +- a[r - k].
template <class T> GW_INLINE void butterfly3(Complex<T>* a) {
  constexpr T kSin = T(0.866025403784438646763723170752936183L);
  const Complex<T> sum = a[1] + a[2], difference = times_minus_i(scale(a[1] - a[2], kSin));
  const Complex<T> middle = add_scaled(a[0], sum, T(-0.5));
  a[0] = a[0] + sum;
  a[1] = middle + difference;
  a[2] = middle - difference;
}
template <class T> GW_INLINE void butterfly4(Complex<T>* a) {
  butterfly2(a[0], a[2]);
  butterfly2(a[1], a[3]);
  a[3] = times_minus_i(a[3]);
  butterfly2(a[0], a[1]);
  butterfly2(a[2], a[3]);
  const Complex<T> second = a[2];  // now in the order 0 2 1 3
  a[2] = a[1];
  a[1] = second;
}
template <class T> GW_INLINE void butterfly5(Complex<T>* a) {
  constexpr T c1 = T(0.309016994374947424102293417182819059L), c2 = T(-0.809016994374947424102293417182819059L);
  constexpr T s1 = T(0.951056516295153572116439333379382143L), s2 = T(0.587785252292473129168705954639072769L);
  const Complex<T> p1 = a[1] + a[4], p2 = a[2] + a[3], m1 = a[1] - a[4], m2 = a[2] - a[3];
  const Complex<T> u1 = add_scaled(add_scaled(a[0], p1, c1), p2, c2), u2 = add_scaled(add_scaled(a[0], p1, c2), p2, c1);
  const Complex<T> v1 = times_minus_i(add_scaled(scale(m1, s1), m2, s2)), v2 = times_minus_i(add_scaled(scale(m1, s2), m2, T(-s1)));
  a[0] = a[0] + p1 + p2;
  a[1] = u1 + v1;
  a[4] = u1 - v1;
  a[2] = u2 + v2;
  a[3] = u2 - v2;
}
template <class T> GW_INLINE void butterfly8(Complex<T>* a) {
  constexpr T kHalfRoot = T(0.707106781186547524400844362104849039L);
  Complex<T> even[4] = {a[0], a[2], a[4], a[6]}, odd[4] = {a[1], a[3], a[5], a[7]};
  butterfly4(even);
  butterfly4(odd);
  odd[1] = Complex<T>{(odd[1].re + odd[1].im) * kHalfRoot, (odd[1].im - odd[1].re) * kHalfRoot};
  odd[2] = times_minus_i(odd[2]);
  odd[3] = Complex<T>{(odd[3].im - odd[3].re) * kHalfRoot, (odd[3].re + odd[3].im) * -kHalfRoot};
#pragma clang loop unroll(full)
  for (int k = 0; k < 4; k++) {
    a[k] = even[k] + odd[k];
    a[k + 4] = even[k] - odd[k];
  }
}

// ---- passes -------------------------------------------------------------------------------------------------------------------------------------------------------------

// For all p < after, q < before: the radix-r transform of from[q + before (p + after k)], k < r, times w^(p k), goes to to[q + before (r p + k)].
template <int radix, class T, class Butterfly>
GW_INLINE void pass(const FftPass& f, const T* twiddles, const T* from, T* to, Butterfly&& butterfly) {
  constexpr size_t kColumn = 2 * L<T>;
  const size_t before = f.before, after = f.after;
  for (size_t p = 0; p < after; p++) {
    const T* w = twiddles + 2 * (f.twiddles + p * (radix - 1));
    for (size_t q = 0; q < before; q++) {
      Complex<T> a[radix];
#pragma clang loop unroll(full)
      for (int k = 0; k < radix; k++) a[k] = load_column(from + kColumn * (q + before * (p + after * size_t(k))));
      butterfly(a);
      T* out = to + kColumn * (q + before * radix * p);
      store_column(out, a[0]);
#pragma clang loop unroll(full)
      for (int k = 1; k < radix; k++) store_column(out + kColumn * before * size_t(k), p ? multiply(a[k], w + 2 * (k - 1)) : a[k]);
    }
  }
}
// Any radix, by the definition. roots: exp(-2 pi i j / n), j < n.
template <class T> void pass_by_definition(const FftPass& f, const T* roots, size_t n, const T* from, T* to) {
  constexpr size_t kColumn = 2 * L<T>;
  const size_t radix = f.radix, before = f.before, after = f.after;
  for (size_t p = 0; p < after; p++) {
    for (size_t q = 0; q < before; q++) {
      for (size_t k = 0; k < radix; k++) {
        Complex<T> sum = load_column(from + kColumn * (q + before * p));
        for (size_t j = 1; j < radix; j++) sum = sum + multiply(load_column(from + kColumn * (q + before * (p + after * j))), roots + 2 * (j * k % radix * (n / radix)));
        if (p && k) sum = multiply(sum, roots + 2 * (p * k * before % n));
        store_column(to + kColumn * (q + before * (radix * p + k)), sum);
      }
    }
  }
}
template <class T> T* transform(const FftPass* passes, size_t count, const T* twiddles, const T* roots, size_t n, T* work) {
  T *from = work, *to = work + 2 * L<T> * n;
  for (size_t i = 0; i < count; i++) {
    const FftPass& f = passes[i];
    switch (f.radix) {
      case 2: pass<2>(f, twiddles, from, to, [](Complex<T>* a) __attribute__((always_inline)) { butterfly2(a[0], a[1]); }); break;
      case 3: pass<3>(f, twiddles, from, to, [](Complex<T>* a) __attribute__((always_inline)) { butterfly3(a); }); break;
      case 4: pass<4>(f, twiddles, from, to, [](Complex<T>* a) __attribute__((always_inline)) { butterfly4(a); }); break;
      case 5: pass<5>(f, twiddles, from, to, [](Complex<T>* a) __attribute__((always_inline)) { butterfly5(a); }); break;
      case 8: pass<8>(f, twiddles, from, to, [](Complex<T>* a) __attribute__((always_inline)) { butterfly8(a); }); break;
      default: pass_by_definition(f, roots, n, from, to);
    }
    T* t = from;
    from = to;
    to = t;
  }
  return from;
}

// ---- memory <-> Columns ----------------------------------------------------------------------------------------------------------------------------------------------------

template <int... I> struct Indices {};
template <int N, int... I> struct MakeIndices : MakeIndices<N - 1, N - 1, I...> {};
template <int... I> struct MakeIndices<0, I...> { using type = Indices<I...>; };
template <class T> using LaneIndices = typename MakeIndices<L<T>>::type;

template <class T, int... I> GW_INLINE Complex<T> deinterleave(Vec<T> a, Vec<T> b, Indices<I...>) {
  return {__builtin_shufflevector(a, b, (2 * I)...), __builtin_shufflevector(a, b, (2 * I + 1)...)};
}
template <class T, int... I> GW_INLINE void interleave(Vec<T> a, Vec<T> b, Vec<T>* low, Vec<T>* high, Indices<I...>) {
  *low = __builtin_shufflevector(a, b, (I / 2 + (I % 2) * L<T>)...);
  *high = __builtin_shufflevector(a, b, (L<T> / 2 + I / 2 + (I % 2) * L<T>)...);
}
// L consecutive complex numbers.
template <class T> GW_INLINE Complex<T> load_complex(const T* p) { return deinterleave(load_vector(p), load_vector(p + L<T>), LaneIndices<T>()); }
template <class T> GW_INLINE void store_complex(T* p, Complex<T> c) {
  Vec<T> low, high;
  interleave(c.re, c.im, &low, &high, LaneIndices<T>());
  store_vector(p, low), store_vector(p + L<T>, high);
}
template <class T> GW_INLINE void transpose(Vec<T>* a) {  // L x L elements: log2(L) perfect shuffles
  Vec<T> b[L<T>];
#pragma clang loop unroll(full)
  for (int step = 1; step < L<T>; step *= 2) {
#pragma clang loop unroll(full)
    for (int r = 0; r < L<T> / 2; r++) interleave(a[r], a[r + L<T> / 2], &b[2 * r], &b[2 * r + 1], LaneIndices<T>());
#pragma clang loop unroll(full)
    for (int r = 0; r < L<T>; r++) a[r] = b[r];
  }
}
template <class T> GW_INLINE void transpose(Complex<T>* a) {
  Vec<T> re[L<T>], im[L<T>];
#pragma clang loop unroll(full)
  for (int r = 0; r < L<T>; r++) re[r] = a[r].re, im[r] = a[r].im;
  transpose<T>(re), transpose<T>(im);
#pragma clang loop unroll(full)
  for (int r = 0; r < L<T>; r++) a[r] = {re[r], im[r]};
}
template <class T> GW_INLINE Complex<T> swapped(Complex<T> c, bool swap) { return swap ? Complex<T>{c.im, c.re} : c; }

template <class T> void load(const T* in, int64_t stride, int64_t dist, int lanes, size_t n, bool swap, T* columns) {
  constexpr size_t kColumn = 2 * L<T>;
  size_t i = 0;
  if (lanes == L<T> && dist == 1) {          // lines side by side
    for (; i < n; i++) store_column(columns + i * kColumn, swapped(load_complex(in + 2 * int64_t(i) * stride), swap));
  } else if (lanes == L<T> && stride == 1) {  // lines one after the other
    for (; i + L<T> <= n; i += L<T>) {
      Complex<T> a[L<T>];
      for (int l = 0; l < L<T>; l++) a[l] = load_complex(in + 2 * (int64_t(i) + l * dist));
      transpose(a);
      for (int k = 0; k < L<T>; k++) store_column(columns + (i + size_t(k)) * kColumn, swapped(a[k], swap));
    }
  }
  for (; i < n; i++) {
    T* c = columns + i * kColumn;
    for (int l = 0; l < L<T>; l++) {
      const T* p = in + 2 * (int64_t(i) * stride + l * dist);
      c[l] = l < lanes ? p[swap] : T(0);
      c[l + L<T>] = l < lanes ? p[!swap] : T(0);
    }
  }
}
template <class T> void store(const T* columns, size_t n, bool swap, T* out, int64_t stride, int64_t dist, int lanes) {
  constexpr size_t kColumn = 2 * L<T>;
  size_t i = 0;
  if (lanes == L<T> && dist == 1) {
    for (; i < n; i++) store_complex(out + 2 * int64_t(i) * stride, swapped(load_column(columns + i * kColumn), swap));
  } else if (lanes == L<T> && stride == 1) {
    for (; i + L<T> <= n; i += L<T>) {
      Complex<T> a[L<T>];
      for (int k = 0; k < L<T>; k++) a[k] = swapped(load_column(columns + (i + size_t(k)) * kColumn), swap);
      transpose(a);
      for (int l = 0; l < L<T>; l++) store_complex(out + 2 * (int64_t(i) + l * dist), a[l]);
    }
  }
  for (; i < n; i++) {
    const T* c = columns + i * kColumn;
    for (int l = 0; l < lanes; l++) {
      T* p = out + 2 * (int64_t(i) * stride + l * dist);
      p[swap] = c[l];
      p[!swap] = c[l + L<T>];
    }
  }
}

template <class T> void twiddle_and_store_tiles(const T* columns, size_t n, const T* base, const T* steps, T* out, size_t tile_distance) {
  constexpr size_t kColumn = 2 * L<T>;
  for (size_t i = 0; i < n; i += L<T>, out += tile_distance) {
    Complex<T> a[L<T>];
    for (size_t k = 0; k < size_t(L<T>); k++) {
      const size_t c = i + k;
      a[k] = c < n ? multiply(load_column(columns + c * kColumn), multiply(load_column(steps + c * kColumn), base + 2 * c)) : Complex<T>{};
    }
    transpose(a);
    for (size_t k = 0; k < size_t(L<T>); k++) store_column(out + k * kColumn, a[k]);
  }
}

template <class T> constexpr FftKernels<T> table() { return {transform<T>, load<T>, store<T>, twiddle_and_store_tiles<T>}; }

}  // namespace

const FftKernels<float> GW_FFT32 = table<float>();
const FftKernels<double> GW_FFT64 = table<double>();

}  // namespace gw::prim
