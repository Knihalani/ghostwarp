// kernels.inl - inner loops, compiled once per instruction set. See kernels.h. The including file defines GW_PRIM_KERNELS (the name of the table) and, for
// AVX-512, GW_PRIM_AVX512. Everything else is in an anonymous namespace.
//
// Vectors are always 64 bytes long, whatever the registers: the compiler splits them for AVX2. That makes the order of floating-point operations, and so
// the result, the same on every machine.

#pragma clang diagnostic ignored "-Wpsabi"  // all functions with vector arguments are inlined
#define GW_INLINE static inline __attribute__((always_inline))

namespace gw::prim {
namespace {

template <class T, int N> using VecN = T __attribute__((vector_size(N * sizeof(T)), aligned(sizeof(T))));
template <class T> inline constexpr int kLanes = 64 / sizeof(T);
template <class T> using Vec = T __attribute__((vector_size(64)));

template <class T> struct UnsignedOf;
template <> struct UnsignedOf<int32_t> { using type = uint32_t; };
template <> struct UnsignedOf<uint32_t> { using type = uint32_t; };
template <> struct UnsignedOf<float> { using type = uint32_t; };
template <> struct UnsignedOf<int64_t> { using type = uint64_t; };
template <> struct UnsignedOf<uint64_t> { using type = uint64_t; };
template <> struct UnsignedOf<double> { using type = uint64_t; };
template <class T> using Unsigned = typename UnsignedOf<T>::type;
template <class T> inline constexpr bool kIsFloat = T(0.5) != T(0);

template <class T> GW_INLINE Vec<T> load(const T* p) { Vec<T> v; __builtin_memcpy(&v, p, 64); return v; }
template <class T> GW_INLINE void store(T* p, Vec<T> v) { __builtin_memcpy(p, &v, 64); }
template <class T> GW_INLINE Vec<T> splat(T x) { return (Vec<T>)(Vec<Unsigned<T>>{} + __builtin_bit_cast(Unsigned<T>, x)); }  // through integers: keeps -0

// ---- operators ---------------------------------------------------------------------------------------------------------------------------------------------

template <class T> constexpr T lowest() { return kIsFloat<T> ? T(-__builtin_inf()) : T(-1) < T(0) ? T(Unsigned<T>(1) << (8 * sizeof(T) - 1)) : T(0); }
template <class T> constexpr T highest() { return kIsFloat<T> ? T(__builtin_inf()) : T(-1) < T(0) ? T(~Unsigned<T>(0) >> 1) : T(~Unsigned<T>(0)); }

// x op identity == x for every x, NaN and -0 included.
template <class T, Op op> constexpr T identity() {
  if constexpr (op == Op::Add) return kIsFloat<T> ? T(-0.0) : T(0);
  else if constexpr (op == Op::Mul) return T(1);
  else if constexpr (op == Op::Min) return highest<T>();
  else if constexpr (op == Op::Max) return lowest<T>();
  else if constexpr (op == Op::And) return T(~Unsigned<T>(0));
  else return T(0);
}
// Integers wrap around. The minimum and the maximum ignore NaN unless everything is NaN.
template <Op op, class T> GW_INLINE Vec<T> apply(Vec<T> a, Vec<T> b) {
  using U = Vec<Unsigned<T>>;
  if constexpr (kIsFloat<T>) {
    if constexpr (op == Op::Add) return a + b;
    else if constexpr (op == Op::Mul) return a * b;
    else if constexpr (op == Op::Min) return ((a < b) | (b != b)) ? a : b;
    else return ((a > b) | (b != b)) ? a : b;
  } else {
    if constexpr (op == Op::Add) return (Vec<T>)((U)a + (U)b);
    else if constexpr (op == Op::Mul) return (Vec<T>)((U)a * (U)b);
    else if constexpr (op == Op::Min) return a < b ? a : b;
    else if constexpr (op == Op::Max) return a > b ? a : b;
    else if constexpr (op == Op::And) return a & b;
    else if constexpr (op == Op::Or) return a | b;
    else return a ^ b;
  }
}

// Calls f.template operator()<op>() for the run-time operator. Bit operations on floating-point numbers are rejected by the caller.
template <class T, class F> GW_INLINE auto dispatch(Op op, F&& f) {
  switch (op) {
    case Op::Mul: return f.template operator()<Op::Mul>();
    case Op::Min: return f.template operator()<Op::Min>();
    case Op::Max: return f.template operator()<Op::Max>();
    case Op::And: if constexpr (!kIsFloat<T>) return f.template operator()<Op::And>(); else break;
    case Op::Or: if constexpr (!kIsFloat<T>) return f.template operator()<Op::Or>(); else break;
    case Op::Xor: if constexpr (!kIsFloat<T>) return f.template operator()<Op::Xor>(); else break;
    default: break;
  }
  return f.template operator()<Op::Add>();
}

// The first `count` elements of p, the rest filled up.
template <class T> GW_INLINE Vec<T> load_part(const T* p, size_t count, T fill) {
  Vec<T> v = splat(fill);
  for (size_t i = 0; i < count; i++) v[i] = p[i];
  return v;
}

// ---- lane movements -------------------------------------------------------------------------------------------------------------------------------------------

template <int... I> struct Indices {};
template <int N, int... I> struct MakeIndices : MakeIndices<N - 1, N - 1, I...> {};
template <int... I> struct MakeIndices<0, I...> { using type = Indices<I...>; };
template <class T> using LaneIndices = typename MakeIndices<kLanes<T>>::type;

// Lanes move up by `by`; the first `by` lanes are the last ones of `below`.
template <int by, class T, int... I> GW_INLINE Vec<T> shift_in(Vec<T> below, Vec<T> v, Indices<I...>) {
  return __builtin_shufflevector(below, v, (kLanes<T> - by + I)...);
}
template <class T, int... I> GW_INLINE Vec<T> splat_last(Vec<T> v, Indices<I...>) { return __builtin_shufflevector(v, v, (I * 0 + kLanes<T> - 1)...); }
template <int half, class T, int... I> GW_INLINE Vec<T> upper_to_lower(Vec<T> v, Indices<I...>) {
  return __builtin_shufflevector(v, v, ((I + half) % kLanes<T>)...);
}

// ---- reduce and scan ----------------------------------------------------------------------------------------------------------------------------------------------

template <Op op, class T> GW_INLINE T fold(Vec<T> v) {
  if constexpr (sizeof(T) == 4) v = apply<op, T>(v, upper_to_lower<8>(v, LaneIndices<T>()));
  v = apply<op, T>(v, upper_to_lower<4>(v, LaneIndices<T>()));
  v = apply<op, T>(v, upper_to_lower<2>(v, LaneIndices<T>()));
  v = apply<op, T>(v, upper_to_lower<1>(v, LaneIndices<T>()));
  return v[0];
}

// Element i goes to accumulator i mod 4 L, L = lanes of a vector.
template <class T> T reduce(const T* x, size_t n, Op which) {
  return dispatch<T>(which, [&]<Op op>() -> T {
    constexpr size_t L = kLanes<T>;
    const Vec<T> none = splat(identity<T, op>());
    Vec<T> a = none, b = none, c = none, d = none;
    size_t i = 0;
    for (; i + 4 * L <= n; i += 4 * L) {
      a = apply<op, T>(a, load(x + i));
      b = apply<op, T>(b, load(x + i + L));
      c = apply<op, T>(c, load(x + i + 2 * L));
      d = apply<op, T>(d, load(x + i + 3 * L));
    }
    Vec<T>* const accumulators[] = {&a, &b, &c, &d};
    for (Vec<T>* v : accumulators) {
      const size_t count = n - i < L ? n - i : L;
      *v = apply<op, T>(*v, load_part(x + i, count, identity<T, op>()));
      i += count;
    }
    return fold<op, T>(apply<op, T>(apply<op, T>(a, b), apply<op, T>(c, d)));
  });
}

template <class T> T scan(const T* x, T* out, size_t n, Op which, T first, bool exclusive, bool stream) {
  return dispatch<T>(which, [&]<Op op>() -> T {
    constexpr size_t L = kLanes<T>;
    const Vec<T> none = splat(identity<T, op>());
    const LaneIndices<T> lanes;
    Vec<T> carry = splat(first);
    auto step = [&](Vec<T> v) __attribute__((always_inline)) {
      v = apply<op, T>(shift_in<1>(none, v, lanes), v);
      v = apply<op, T>(shift_in<2>(none, v, lanes), v);
      v = apply<op, T>(shift_in<4>(none, v, lanes), v);
      if constexpr (sizeof(T) == 4) v = apply<op, T>(shift_in<8>(none, v, lanes), v);
      const Vec<T> before = carry, result = apply<op, T>(carry, v);
      carry = apply<op, T>(carry, splat_last(v, lanes));
      return exclusive ? shift_in<1>(before, result, lanes) : result;
    };
    size_t i = 0;
    if (stream) for (; i + L <= n; i += L) __builtin_nontemporal_store(step(load(x + i)), reinterpret_cast<Vec<T>*>(out + i));
    else for (; i + L <= n; i += L) store(out + i, step(load(x + i)));
    if (i < n) {
      const Vec<T> v = step(load_part(x + i, n - i, identity<T, op>()));
      for (size_t k = 0; i + k < n; k++) out[i + k] = v[k];
    }
    return carry[0];
  });
}

// ---- selection ------------------------------------------------------------------------------------------------------------------------------------------------------

size_t count_flags(const uint8_t* flags, size_t n) {
  using Bytes = uint8_t __attribute__((vector_size(64)));
  size_t total = 0, i = 0;
  while (i + 64 <= n) {
    Bytes sum = {};
    for (int k = 0; k < 255 && i + 64 <= n; k++, i += 64) {
      Bytes f;
      __builtin_memcpy(&f, flags + i, 64);
      sum -= (Bytes)(f != 0);
    }
    for (int b = 0; b < 64; b++) total += sum[b];
  }
  for (; i < n; i++) total += flags[i] != 0;
  return total;
}

#ifdef GW_PRIM_AVX512
// Writes the lanes of v selected by k to *out, packed; touches nothing behind them.
template <class T> GW_INLINE void append(T** out, __mmask16 k, __m512i v) {
  if constexpr (sizeof(T) == 4) {
    const int count = __builtin_popcount(k);
    _mm512_mask_storeu_epi32(*out, __mmask16(_bzhi_u32(0xffff, count)), _mm512_maskz_compress_epi32(k, v));
    *out += count;
  } else {
    const int count = __builtin_popcount(k & 0xff);
    _mm512_mask_storeu_epi64(*out, __mmask8(_bzhi_u32(0xff, count)), _mm512_maskz_compress_epi64(__mmask8(k), v));
    *out += count;
  }
}
#endif

template <class T> void split(const T* x, const uint8_t* flags, size_t n, T* kept, T* rest) {
  size_t i = 0;
#ifdef GW_PRIM_AVX512
  constexpr uint32_t kAll = kLanes<T> == 16 ? 0xffff : 0xff;
  for (; i + 16 <= n; i += 16) {
    const uint32_t k = _mm_test_epi8_mask(_mm_loadu_si128(reinterpret_cast<const __m128i*>(flags + i)), _mm_set1_epi8(-1));
    for (int part = 0; part < 16 / kLanes<T>; part++) {
      const uint32_t m = k >> (part * 8) & kAll;
      const __m512i v = _mm512_loadu_si512(x + i + part * 8);
      append(&kept, __mmask16(m), v);
      if (rest) append(&rest, __mmask16(~m & kAll), v);
    }
  }
#endif
  for (; i < n; i++) {
    if (flags[i]) *kept++ = x[i];
    else if (rest) *rest++ = x[i];
  }
}

// Signed integers in the order of topk: NaN is the lowest, -0 and +0 are equal.
template <class T> struct ImageOf { using type = int32_t; };
template <> struct ImageOf<int64_t> { using type = int64_t; };
template <> struct ImageOf<uint64_t> { using type = int64_t; };
template <> struct ImageOf<double> { using type = int64_t; };
template <class T> GW_INLINE Vec<typename ImageOf<T>::type> image(Vec<T> x) {
  using I = typename ImageOf<T>::type;
  using VI = Vec<I>;
  constexpr int kTop = 8 * sizeof(T) - 1;
  if constexpr (kIsFloat<T>) {
    const VI bits = (VI)(x + T(0));
    const VI ordered = bits ^ (VI)((Vec<Unsigned<T>>)(bits >> kTop) >> 1);
    return (x != x) ? splat(lowest<I>()) : ordered;
  } else if constexpr (T(-1) < T(0)) {
    return x;
  } else {
    return (VI)(x ^ (Unsigned<T>(1) << kTop));
  }
}

template <class T> size_t select_at_least(const T* x, size_t n, typename ImageOf<T>::type least, uint32_t first, typename ImageOf<T>::type* images, uint32_t* indices,
                                          size_t room, size_t* count) {
  using I = typename ImageOf<T>::type;
  constexpr size_t L = kLanes<T>;
  size_t c = *count, i = 0;
  const Vec<I> limit = splat(least);
  for (; i < n && c + L <= room; i += L) {
    const size_t valid = n - i < L ? n - i : L;
    const Vec<I> v = image<T>(valid == L ? load(x + i) : load_part(x + i, valid, T(0)));
    const Vec<I> hit = v >= limit;
#ifdef GW_PRIM_AVX512
    uint32_t mask;
    if constexpr (L == 16) mask = _mm512_movepi32_mask((__m512i)hit);
    else mask = _mm512_movepi64_mask((__m512i)hit);
#else
    uint32_t mask = 0;
    I any = 0;
    for (size_t l = 0; l < L; l++) any |= hit[l];
    if (any) for (size_t l = 0; l < L; l++) mask |= uint32_t(hit[l] & 1) << l;
#endif
    if (valid < L) mask &= (1u << valid) - 1;
    for (; mask; mask &= mask - 1) {
      const int l = __builtin_ctz(mask);
      images[c] = v[l];
      indices[c++] = first + uint32_t(i) + uint32_t(l);
    }
  }
  *count = c;
  return i < n ? i : n;
}

// ---- histogram ----------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> void even_bins(const T* x, size_t n, T lo, T hi, uint32_t count, uint32_t* bins) {
  if constexpr (kIsFloat<T>) {
    const T scale = T(count) / (hi - lo);
    const T last = T(count - 1);
    for (size_t i = 0; i < n; i++) {
      const bool inside = (x[i] >= lo) & (x[i] < hi);
      const T position = inside ? (x[i] - lo) * scale : T(0);
      const uint32_t bin = uint32_t(int64_t(position < last ? position : last));
      bins[i] = inside ? bin : count;
    }
  } else if constexpr (sizeof(T) == 4) {
    const uint32_t width = uint32_t(hi) - uint32_t(lo);
    const double scale = double(count) / width;
    for (size_t i = 0; i < n; i++) {  // floor(offset * count / width): an estimate that is off by at most one, and a correction
      const bool inside = (x[i] >= lo) & (x[i] < hi);
      const uint32_t offset = inside ? uint32_t(x[i]) - uint32_t(lo) : 0;
      const int64_t estimate = int64_t(double(offset) * scale);
      const int64_t remainder = int64_t(uint64_t(offset) * count - uint64_t(estimate) * width);
      const int64_t bin = estimate - (remainder < 0) + (remainder >= int64_t(width));
      bins[i] = inside ? uint32_t(bin) : count;
    }
  } else {
    const uint64_t width = uint64_t(hi) - uint64_t(lo);
    for (size_t i = 0; i < n; i++) {
      const bool inside = (x[i] >= lo) & (x[i] < hi);
      bins[i] = inside ? uint32_t((unsigned __int128)(uint64_t(x[i]) - uint64_t(lo)) * count / width) : count;
    }
  }
}

// ---- sparse matrices -----------------------------------------------------------------------------------------------------------------------------------------------------

GW_INLINE float finish_row(float sum, float alpha, float beta, const float* y) { return beta == 0 ? alpha * sum : __builtin_fmaf(beta, *y, alpha * sum); }

// Rows with fewer than kShortRow entries are summed from left to right, longer ones in 16 interleaved partial sums.
constexpr int kShortRow = 8;
void spmv_csr(const CsrView& a, int64_t row_begin, int64_t row_end, const float* x, float* y, float alpha, float beta) {
  for (int64_t r = row_begin; r < row_end; r++) {
    const int32_t begin = a.rowptr[r], end = a.rowptr[r + 1];
    float sum = 0;
    if (end - begin < kShortRow) {
      for (int32_t i = begin; i < end; i++) sum = __builtin_fmaf(a.val[i], x[a.col[i]], sum);
    } else {
      Vec<float> partial = {};
#ifdef GW_PRIM_AVX512
      for (int32_t i = begin; i < end; i += 16) {
        const __mmask16 k = end - i >= 16 ? __mmask16(0xffff) : __mmask16((1u << (end - i)) - 1);
        const __m512i col = _mm512_maskz_loadu_epi32(k, a.col + i);
        const __m512 gathered = _mm512_mask_i32gather_ps(_mm512_setzero_ps(), k, col, x, 4);
        partial = _mm512_mask3_fmadd_ps(_mm512_maskz_loadu_ps(k, a.val + i), gathered, partial, k);
      }
#else
      for (int32_t i = begin; i < end; i++) partial[(i - begin) % 16] = __builtin_fmaf(a.val[i], x[a.col[i]], partial[(i - begin) % 16]);
#endif
      sum = fold<Op::Add, float>(partial);
    }
    y[r] = finish_row(sum, alpha, beta, y + r);
  }
}

// col is -1 in padding.
void spmv_sell(const SellView& a, int64_t chunk_begin, int64_t chunk_end, const float* x, float* y, float alpha, float beta) {
  for (int64_t c = chunk_begin; c < chunk_end; c++) {
    Vec<float> sum = {};
    for (int64_t i = a.chunk_off[c]; i < a.chunk_off[c + 1]; i += 16) {
#ifdef GW_PRIM_AVX512
      const __m512i col = _mm512_loadu_si512(a.col + i);
      const __mmask16 k = _mm512_cmpge_epi32_mask(col, _mm512_setzero_si512());
      const __m512 gathered = _mm512_mask_i32gather_ps(_mm512_setzero_ps(), k, col, x, 4);
      sum = _mm512_mask3_fmadd_ps(_mm512_loadu_ps(a.val + i), gathered, sum, k);
#else
      for (int l = 0; l < 16; l++) if (a.col[i + l] >= 0) sum[l] = __builtin_fmaf(a.val[i + l], x[a.col[i + l]], sum[l]);
#endif
    }
    const int32_t* perm = a.perm + c * 16;
    for (int l = 0; l < 16; l++) if (perm[l] >= 0) y[perm[l]] = finish_row(sum[l], alpha, beta, y + perm[l]);
  }
}

// ---- random numbers -------------------------------------------------------------------------------------------------------------------------------------------------------

struct Product { Vec<uint32_t> high, low; };
GW_INLINE Product multiply(Vec<uint32_t> a, uint32_t m) {  // 32 x 32 -> 64 bits: even and odd lanes apart
  constexpr uint64_t kLow = 0xffffffff;
  const Vec<uint64_t> w = (Vec<uint64_t>)a, even = (w & kLow) * uint64_t(m), odd = (w >> 32) * uint64_t(m);
  return {(Vec<uint32_t>)((even >> 32) | (odd & ~kLow)), (Vec<uint32_t>)((even & kLow) | (odd << 32))};
}

void philox_bits(uint64_t key, uint64_t counter_hi, uint64_t block, size_t groups, uint32_t* out) {
  for (size_t g = 0; g < groups; g++, block += 16, out += 64) {
    // Lane l computes block l / 4 + 4 * (l % 4), so that a transposition inside 128-bit pieces puts the words in order.
    Vec<uint32_t> c0, c1, c2 = splat(uint32_t(counter_hi)), c3 = splat(uint32_t(counter_hi >> 32));
    for (int l = 0; l < 16; l++) {
      const uint64_t b = block + uint64_t(l / 4 + 4 * (l % 4));
      c0[l] = uint32_t(b);
      c1[l] = uint32_t(b >> 32);
    }
    uint32_t k0 = uint32_t(key), k1 = uint32_t(key >> 32);
#pragma clang loop unroll(full)
    for (int round = 0; round < 10; round++) {
      const Product p0 = multiply(c0, 0xD2511F53u), p1 = multiply(c2, 0xCD9E8D57u);
      c0 = p1.high ^ c1 ^ k0;
      c1 = p1.low;
      c2 = p0.high ^ c3 ^ k1;
      c3 = p0.low;
      k0 += 0x9E3779B9u;
      k1 += 0xBB67AE85u;
    }
    const Vec<uint32_t> a = __builtin_shufflevector(c0, c1, 0, 16, 1, 17, 4, 20, 5, 21, 8, 24, 9, 25, 12, 28, 13, 29);
    const Vec<uint32_t> b = __builtin_shufflevector(c0, c1, 2, 18, 3, 19, 6, 22, 7, 23, 10, 26, 11, 27, 14, 30, 15, 31);
    const Vec<uint32_t> c = __builtin_shufflevector(c2, c3, 0, 16, 1, 17, 4, 20, 5, 21, 8, 24, 9, 25, 12, 28, 13, 29);
    const Vec<uint32_t> d = __builtin_shufflevector(c2, c3, 2, 18, 3, 19, 6, 22, 7, 23, 10, 26, 11, 27, 14, 30, 15, 31);
    // a: words 0 1 of lanes 0 1 | 4 5 | 8 9 | 12 13; lanes 0..3 hold blocks 0 4 8 12, lanes 4..7 blocks 1 5 9 13 and so on.
    store(out, __builtin_shufflevector(a, c, 0, 1, 16, 17, 4, 5, 20, 21, 8, 9, 24, 25, 12, 13, 28, 29));
    store(out + 16, __builtin_shufflevector(a, c, 2, 3, 18, 19, 6, 7, 22, 23, 10, 11, 26, 27, 14, 15, 30, 31));
    store(out + 32, __builtin_shufflevector(b, d, 0, 1, 16, 17, 4, 5, 20, 21, 8, 9, 24, 25, 12, 13, 28, 29));
    store(out + 48, __builtin_shufflevector(b, d, 2, 3, 18, 19, 6, 7, 22, 23, 10, 11, 26, 27, 14, 15, 30, 31));
  }
}

void uniform(const uint32_t* words, float* out, size_t n) {
  for (size_t i = 0; i < n; i++) out[i] = float(int32_t(words[i] >> 8)) * 0x1p-24f;
}

// -ln(u) for u = k * 2^-24, k = 1 .. 2^24.
GW_INLINE float minus_log(float u) {
  const uint32_t bits = __builtin_bit_cast(uint32_t, u) - 0x3f400000u;             // u = m * 2^e, m in [0.75, 1.5)
  const float e = float(int32_t(bits) >> 23);
  const float r = __builtin_bit_cast(float, (bits & 0x7fffffu) + 0x3f400000u) - 1.0f;
  float p = 0x1.de0d84p-5f;                                                        // log1p(r) = r + r^2 p(r), |error of p| < 3.3e-7 p (sollya, fpminimax)
  p = __builtin_fmaf(p, r, -0x1.f928e8p-4f);
  p = __builtin_fmaf(p, r, 0x1.316186p-3f);
  p = __builtin_fmaf(p, r, -0x1.575b6ap-3f);
  p = __builtin_fmaf(p, r, 0x1.993084p-3f);
  p = __builtin_fmaf(p, r, -0x1.ffef4ap-3f);
  p = __builtin_fmaf(p, r, 0x1.5555cep-2f);
  p = __builtin_fmaf(p, r, -0x1.000004p-1f);
  const float log1p = __builtin_fmaf(p * r, r, r);
  return -__builtin_fmaf(e, 0x1.62e43p-1f, log1p);
}

void normal(const uint32_t* words, float* out, size_t pairs) {
#pragma clang loop vectorize(enable) interleave(disable)
  for (size_t i = 0; i < pairs; i++) {
    const uint32_t w0 = words[2 * i], w1 = words[2 * i + 1];
    const float radius = __builtin_sqrtf(2.0f * minus_log(float(int32_t(w0 >> 8) + 1) * 0x1p-24f));
    // The angle is w1 / 2^32 turns: a multiple q of a quarter turn and a rest in [-1/8, 1/8].
    const uint32_t q = (w1 + 0x20000000u) >> 30;
    const float t = float(int32_t(w1 - (q << 30))) * 0x1.921fb6p-30f;               // radians, |t| <= pi/4
    const float s = t * t;
    const float sine = __builtin_fmaf(__builtin_fmaf(__builtin_fmaf(-0x1.a01a02p-13f, s, 0x1.111112p-7f), s, -0x1.555556p-3f) * s, t, t);
    const float cosine = __builtin_fmaf(__builtin_fmaf(__builtin_fmaf(__builtin_fmaf(0x1.a01a02p-16f, s, -0x1.6c16c2p-10f), s, 0x1.555556p-5f), s, -0.5f), s, 1.0f);
    const float a = q & 1 ? sine : cosine, b = q & 1 ? cosine : sine;
    out[2 * i] = radius * __builtin_bit_cast(float, __builtin_bit_cast(uint32_t, a) ^ (((q + 1) & 2) << 30));
    out[2 * i + 1] = radius * __builtin_bit_cast(float, __builtin_bit_cast(uint32_t, b) ^ ((q & 2) << 30));
  }
}

// ---- transposition ----------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T, int... I> GW_INLINE void interleave(Vec<T> a, Vec<T> b, Vec<T>* low, Vec<T>* high, Indices<I...>) {
  constexpr int L = kLanes<T>;
  *low = __builtin_shufflevector(a, b, (I / 2 + (I % 2) * L)...);
  *high = __builtin_shufflevector(a, b, (L / 2 + I / 2 + (I % 2) * L)...);
}
// A square of L x L elements: log2(L) perfect shuffles.
template <class T> GW_INLINE void transpose_square(const T* in, size_t ld_in, T* out, size_t ld_out) {
  constexpr int L = kLanes<T>;
  Vec<T> a[L], b[L];
#pragma clang loop unroll(full)
  for (int r = 0; r < L; r++) a[r] = load(in + size_t(r) * ld_in);
#pragma clang loop unroll(full)
  for (int step = 1; step < L; step *= 2) {
#pragma clang loop unroll(full)
    for (int r = 0; r < L / 2; r++) interleave(a[r], a[r + L / 2], &b[2 * r], &b[2 * r + 1], LaneIndices<T>());
#pragma clang loop unroll(full)
    for (int r = 0; r < L; r++) a[r] = b[r];
  }
#pragma clang loop unroll(full)
  for (int r = 0; r < L; r++) store(out + size_t(r) * ld_out, a[r]);
}
template <class T> void transpose_block(const T* in, size_t ld_in, T* out, size_t ld_out, size_t rows, size_t cols) {
  constexpr size_t L = kLanes<T>;
  const size_t whole_rows = rows / L * L, whole_cols = cols / L * L;
  for (size_t r = 0; r < whole_rows; r += L)
    for (size_t c = 0; c < whole_cols; c += L) transpose_square(in + r * ld_in + c, ld_in, out + c * ld_out + r, ld_out);
  for (size_t r = 0; r < rows; r++)
    for (size_t c = r < whole_rows ? whole_cols : 0; c < cols; c++) out[c * ld_out + r] = in[r * ld_in + c];
}

template <class T> constexpr ValueKernels<T> value_kernels() { return {reduce<T>, scan<T>, split<T>, select_at_least<T>, even_bins<T>}; }

}  // namespace

const Kernels GW_PRIM_KERNELS = {value_kernels<int32_t>(),
                                 value_kernels<uint32_t>(),
                                 value_kernels<int64_t>(),
                                 value_kernels<uint64_t>(),
                                 value_kernels<float>(),
                                 value_kernels<double>(),
                                 count_flags,
                                 spmv_csr,
                                 spmv_sell,
                                 philox_bits,
                                 uniform,
                                 normal,
                                 transpose_block<uint32_t>,
                                 transpose_block<uint64_t>};

}  // namespace gw::prim
