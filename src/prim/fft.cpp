// fft.cpp - Fourier transforms with the conventions of cuFFT, any length, any rank.
//
// Everything is made of transforms of lines. `Line` transforms L lines at once, one per vector lane, in buffers that fit the cache, for lengths up to kLongest:
// Stockham passes of radix 8 5 4 3 2, other primes up to 13 by the definition, and Bluestein's algorithm for lengths with larger prime factors.
//
// A single line, and every line longer than kLongest, uses the four-step algorithm: with n = n1 n2, input index j1 n2 + j2, output index k1 + n1 k2,
//   X[k1 + n1 k2] = sum over j2 of w_n2^(j2 k2) w_n^(j2 k1) (sum over j1 of w_n1^(j1 k1) x[j1 n2 + j2]).
// The inner sums are n2 lines of length n1 lying side by side, the outer ones n1 lines of length n2. In between, the data lies in tiles so that both halves read and write
// memory sequentially.
//
// Two real lines are transformed as one complex line (one as real, one as imaginary part) and separated by symmetry. Inverse transforms are forward transforms with
// real and imaginary parts exchanged on both sides.
#include <cmath>
#include <memory>
#include <new>
#include <vector>

#include "prim/fft_kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kLongest = 8192;
constexpr int kMaxRank = 8;
constexpr double kNsPerElementStep = 0.12;  // time per element and factor of two of the length

template <class T> const FftKernels<T>& fft_kernels();
template <> const FftKernels<float>& fft_kernels() { return isa() >= Isa::Avx512Base ? kAvx512Fft32 : kBaselineFft32; }
template <> const FftKernels<double>& fft_kernels() { return isa() >= Isa::Avx512Base ? kAvx512Fft64 : kBaselineFft64; }

// exp(-2 pi i k / n), correctly rounded for practical purposes: the angle is reduced to an eighth of a turn exactly.
struct Root { double re, im; };
Root root(uint64_t k, uint64_t n) {
  k %= n;
  const uint64_t eighth = k * 8 / n;
  const uint64_t quarter = (eighth + 1) / 2;
  const long double angle = 2 * 3.14159265358979323846264338327950288L * ((long double)(k * 4) - (long double)(quarter * n)) / (long double)(4 * n);
  const double c = double(std::cos(angle)), s = double(std::sin(angle));
  switch (quarter % 4) {
    case 0: return {c, -s};
    case 1: return {-s, -c};
    case 2: return {-c, s};
    default: return {s, c};
  }
}

size_t largest_prime_factor(size_t n) {
  size_t largest = 1;
  for (size_t p = 2; p * p <= n; p++) while (n % p == 0) n /= p, largest = p;
  return std::max(largest, n);
}

// ---- lines -----------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> class Line {
 public:
  static constexpr int L = kFftLanes<T>;
  static constexpr size_t kColumn = 2 * L;

  explicit Line(size_t n) : n_(n) {
    if (largest_prime_factor(n) > 13) {
      size_t m = 1;
      while (m < 2 * n - 1) m *= 2;
      convolution_ = std::make_unique<Line>(m);
      prepare_bluestein(m);
      return;
    }
    size_t rest = n, before = 1;
    for (uint32_t radix : {8, 5, 4, 3, 2, 7, 11, 13}) {
      while (rest % radix == 0) {
        rest /= radix;
        add_pass(radix, before, rest);
        before *= radix;
      }
    }
    if (std::any_of(passes_.begin(), passes_.end(), [](const FftPass& p) { return p.radix > 5 && p.radix != 8; })) {
      for (size_t k = 0; k < n; k++) push(&roots_, root(k, n));
    }
  }

  size_t length() const { return n_; }
  // Values of type T that transform() needs.
  size_t work_size() const { return convolution_ ? convolution_->work_size() : 2 * n_ * kColumn; }

  // Forward transform of the n Columns at `work`. Returns where the result is, inside work.
  T* transform(T* work) const {
    if (!convolution_) return fft_kernels<T>().transform(passes_.data(), passes_.size(), twiddles_.data(), roots_.data(), n_, work);
    // Bluestein: with c[k] = w^(k^2 / 2), X[k] = c[k] * (x c convolved with 1 / c)[k].
    const size_t m = convolution_->n_;
    for (size_t k = 0; k < n_; k++) multiply(work + k * kColumn, &chirp_[2 * k], false);
    std::memset(work + n_ * kColumn, 0, (m - n_) * kColumn * sizeof(T));
    T* spectrum = convolution_->transform(work);
    for (size_t k = 0; k < m; k++) multiply(spectrum + k * kColumn, &filter_[2 * k], true);  // conjugated: the next forward transform is then an inverse one
    if (spectrum != work) std::memcpy(work, spectrum, m * kColumn * sizeof(T));
    T* result = convolution_->transform(work);
    for (size_t k = 0; k < n_; k++) {
      conjugate(result + k * kColumn);
      multiply(result + k * kColumn, &chirp_[2 * k], false);
    }
    return result;
  }

 private:
  static void push(std::vector<T>* v, Root r) { v->push_back(T(r.re)), v->push_back(T(r.im)); }
  void add_pass(uint32_t radix, size_t before, size_t after) {
    passes_.push_back({radix, uint32_t(before), uint32_t(after), twiddles_.size() / 2});
    if (radix > 5 && radix != 8) return;
    for (size_t p = 0; p < after; p++)
      for (uint32_t k = 1; k < radix; k++) push(&twiddles_, root(p * k * before, n_));
  }
  void prepare_bluestein(size_t m) {
    std::vector<Root> chirp(n_);
    for (size_t k = 0; k < n_; k++) push(&chirp_, chirp[k] = root(uint64_t(k) * k % (2 * n_), 2 * n_));
    // The transform of 1 / c, extended periodically, divided by m: computed directly in long double precision would be quadratic, so use a transform in double.
    std::vector<double> work(Line<double>(m).work_size());
    constexpr size_t kWide = Line<double>::kColumn, kWideLanes = Line<double>::L;
    for (size_t k = 0; k < n_; k++) {
      for (size_t at : {k, (m - k) % m}) work[at * kWide] = chirp[k].re, work[at * kWide + kWideLanes] = -chirp[k].im;
    }
    const double* spectrum = Line<double>(m).transform(work.data());
    for (size_t k = 0; k < m; k++) push(&filter_, {spectrum[k * kWide] / double(m), spectrum[k * kWide + kWideLanes] / double(m)});
  }
  static void multiply(T* column, const T* w, bool conjugate_result) {
    for (int l = 0; l < L; l++) {
      const T re = column[l] * w[0] - column[l + L] * w[1], im = column[l] * w[1] + column[l + L] * w[0];
      column[l] = re;
      column[l + L] = conjugate_result ? -im : im;
    }
  }
  static void conjugate(T* column) { for (int l = 0; l < L; l++) column[l + L] = -column[l + L]; }

  size_t n_;
  std::vector<FftPass> passes_;
  std::vector<T> twiddles_, roots_;
  std::unique_ptr<Line> convolution_;  // Bluestein only, like the next two
  std::vector<T> chirp_, filter_;
};

// ---- one long line --------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> class FourStep {
 public:
  static constexpr size_t L = kFftLanes<T>, kColumn = 2 * L;

  FourStep(size_t n1, size_t n2) : n1_(n1), n2_(n2), first_(n1), second_(n2) {
    const size_t n = n1 * n2;
    while ((size_t(1) << 2 * low_bits_) < n) low_bits_++;
    for (size_t i = 0; i < size_t(1) << low_bits_; i++) low_.push_back(root(i, n));
    for (size_t i = 0; i <= n >> low_bits_; i++) high_.push_back(root(i << low_bits_, n));
    steps_.resize(n1 * kColumn);
    for (size_t k = 0; k < n1; k++) {
      for (size_t l = 0; l < L; l++) {
        const Root r = root(k * l, n);
        steps_[k * kColumn + l] = T(r.re), steps_[k * kColumn + l + L] = T(r.im);
      }
    }
  }
  // Splits n into factors that Line can handle, close to each other. False if there are none.
  static bool factor(size_t n, size_t* n1, size_t* n2) {
    for (size_t a = size_t(std::sqrt(double(n)) + 0.5); a >= 2; a--) {
      if (n % a) continue;
      *n1 = a, *n2 = n / a;
      return n / a <= kLongest;
    }
    return false;
  }
  size_t length() const { return n1_ * n2_; }
  size_t work_size() const { return std::max(first_.work_size() + 2 * n1_, second_.work_size()); }  // per slot
  size_t temporary_size() const { return tiles() * n2_padded() * kColumn; }                          // for all

  void transform(Run& run, const T* in, int64_t istride, T* out, int64_t ostride, bool swap, T* temporary, T* work, size_t work_distance) const {
    const FftKernels<T>& k = fft_kernels<T>();
    const double ns = kNsPerElementStep * std::log2(double(length())) / 2;
    const size_t tile_distance = n2_padded() * kColumn;
    // Columns j2 .. j2 + L. Column j1 of the tile that holds k1 / L starts with row j2.
    run.blocks(div_ceil(n2_, L), double(n1_ * L) * ns, [&](size_t b, uint32_t slot) {
      const size_t j2 = b * L, lanes = std::min(L, n2_ - j2);
      T *base = work + run.index_of(slot) * work_distance, *columns = align_up<T>(base + 2 * n1_);
      k.load(in + 2 * int64_t(j2) * istride, int64_t(n2_) * istride, istride, int(lanes), n1_, swap, columns);
      const T* spectrum = first_.transform(columns);
      for (size_t k1 = 0; k1 < n1_; k1++) {
        const Root w = twiddle(j2 * k1);
        base[2 * k1] = T(w.re), base[2 * k1 + 1] = T(w.im);
      }
      k.twiddle_and_store_tiles(spectrum, n1_, base, steps_.data(), temporary + j2 * kColumn, tile_distance);
    });
    run.blocks(tiles(), double(n2_ * L) * ns, [&](size_t t, uint32_t slot) {
      T* columns = align_up<T>(work + run.index_of(slot) * work_distance);
      std::memcpy(columns, temporary + t * tile_distance, n2_ * kColumn * sizeof(T));
      const T* spectrum = second_.transform(columns);
      k.store(spectrum, n2_, swap, out + 2 * int64_t(t * L) * ostride, int64_t(n1_) * ostride, ostride, int(std::min(L, n1_ - t * L)));
    });
  }

 private:
  size_t tiles() const { return div_ceil(n1_, L); }
  size_t n2_padded() const { return div_ceil(n2_, L) * L; }
  Root twiddle(uint64_t i) const {
    const Root a = high_[i >> low_bits_], b = low_[i & ((uint64_t(1) << low_bits_) - 1)];
    return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
  }
  size_t n1_, n2_;
  Line<T> first_, second_;
  int low_bits_ = 0;
  std::vector<Root> low_, high_;  // w_n^i for i < 2^low_bits_, and for its multiples
  std::vector<T> steps_;          // w_n^(k l) for k < n1, lanes l
};

// ---- plans ---------------------------------------------------------------------------------------------------------------------------------------------------------------------

struct Layout { int64_t stride[kMaxRank], dist; };  // of complex numbers, or of real numbers on the real side

}  // namespace

struct FftPlan {
  virtual ~FftPlan() = default;
  virtual size_t scratch() const = 0;
  virtual gwResult execute(const Ctx& c, const void* in, void* out, bool inverse) const = 0;
};

namespace {

template <class T> class TypedPlan final : public FftPlan {
  static constexpr int L = kFftLanes<T>;
  static constexpr size_t kColumn = 2 * L;
  enum class Kind { Complex, RealToComplex, ComplexToReal };

 public:
  TypedPlan(int rank, const int64_t* n, FftType type, int64_t istride, int64_t idist, int64_t ostride, int64_t odist, int64_t batch) : rank_(rank), batch_(batch) {
    kind_ = type == FftType::R2C || type == FftType::D2Z ? Kind::RealToComplex : type == FftType::C2R || type == FftType::Z2D ? Kind::ComplexToReal : Kind::Complex;
    const int64_t half = n[rank - 1] / 2 + 1;
    in_.dist = idist, out_.dist = odist;
    real_in_place_.dist = kind_ == Kind::RealToComplex ? idist : odist;
    int64_t si = istride, so = ostride, packed = 1, padded = 1;
    for (int a = rank - 1; a >= 0; a--) {
      n_[a] = n[a];
      const bool last = a == rank - 1;
      in_.stride[a] = si, out_.stride[a] = so, packed_.stride[a] = packed, real_in_place_.stride[a] = padded;
      padded *= last ? 2 * half : n[a];
      si *= last && kind_ == Kind::ComplexToReal ? half : n[a];
      so *= last && kind_ == Kind::RealToComplex ? half : n[a];
      packed *= last && kind_ != Kind::Complex ? half : n[a];
      make_axis(a, last);
    }
    packed_.dist = packed;
    for (int a = 0; a < rank; a++) work_ = std::max(work_, axes_[a].line ? axes_[a].line->work_size() : axes_[a].long_line->work_size());
    work_ = div_ceil(work_ + kColumn, kColumn) * kColumn;  // distance between the buffers of two slots
    for (int a = 0; a < rank; a++) if (axes_[a].long_line) temporary_ = std::max(temporary_, axes_[a].long_line->temporary_size());
    if (axes_[rank - 1].long_line && kind_ != Kind::Complex) long_real_ = 2 * size_t(n[rank - 1]);
    if (kind_ == Kind::ComplexToReal && rank > 1) {
      group_ = std::clamp<int64_t>(int64_t((size_t(8) << 20) / sizeof(T)) / packed, 1, batch);
      intermediate_ = size_t(group_ * packed) * 2;
    }
  }

  size_t scratch() const override {
    return scratch_for<T>(rt::num_slots() * work_) + scratch_for<T>(temporary_) + scratch_for<T>(long_real_) + scratch_for<T>(intermediate_);
  }

  gwResult execute(const Ctx& c, const void* input, void* output, bool inverse) const override {
    if (!input || !output) return GW_ERROR_INVALID_VALUE;
    const bool in_place = input == output;
    if (in_place && !layouts_match()) return GW_ERROR_INVALID_VALUE;
    if ((kind_ == Kind::RealToComplex && inverse) || (kind_ == Kind::ComplexToReal && !inverse)) inverse = kind_ == Kind::ComplexToReal;  // the type decides, as in cufftExecR2C
    Run run(c);
    Scratch scratch(c);
    Buffers b;
    b.work = scratch.take<T>(run.slots() * work_);
    b.temporary = scratch.take<T>(temporary_);
    b.long_real = scratch.take<T>(long_real_);
    T* intermediate = scratch.take<T>(intermediate_);
    if (!b.work || !b.temporary || !b.long_real || !intermediate) return GW_ERROR_INVALID_VALUE;
    const T* in = static_cast<const T*>(input);
    T* out = static_cast<T*>(output);
    const int last = rank_ - 1;
    switch (kind_) {
      case Kind::Complex:
        complex_axis(run, b, last, in, in_, out, out_, batch_, inverse, n_[last]);
        for (int a = last - 1; a >= 0; a--) complex_axis(run, b, a, out, out_, out, out_, batch_, inverse, n_[last]);
        break;
      case Kind::RealToComplex:
        real_to_complex(run, b, in, in_place ? real_in_place_ : in_, out);
        for (int a = last - 1; a >= 0; a--) complex_axis(run, b, a, out, out_, out, out_, batch_, false, n_[last] / 2 + 1);
        break;
      case Kind::ComplexToReal:
        if (rank_ == 1) {
          complex_to_real(run, b, in, in_, out, in_place ? real_in_place_ : out_, batch_);
          break;
        }
        for (int64_t first = 0; first < batch_; first += group_) {  // the input must not be overwritten
          const int64_t count = std::min(group_, batch_ - first);
          const T* from = in + 2 * first * in_.dist;
          for (int a = 0; a < last; a++) complex_axis(run, b, a, a ? intermediate : from, a ? packed_ : in_, intermediate, packed_, count, true, n_[last] / 2 + 1);
          complex_to_real(run, b, intermediate, packed_, out + first * out_.dist, in_place ? real_in_place_ : out_, count);
        }
        break;
    }
    return run.result();
  }

 private:
  struct Axis { std::unique_ptr<Line<T>> line; std::unique_ptr<FourStep<T>> long_line; };
  struct Buffers { T *work, *temporary, *long_real; };  // work: work_ values per slot

  // Lines along one axis: all index combinations of the other axes and the batch. `width` is the extent of the last axis in complex numbers.
  struct Lines {
    int64_t count = 1;
    int64_t extent[kMaxRank + 1], in[kMaxRank + 1], out[kMaxRank + 1];
    int dims = 0;
    void add(int64_t n, int64_t in_stride, int64_t out_stride) {
      if (n == 1) return;
      extent[dims] = n, in[dims] = in_stride, out[dims++] = out_stride;
      count *= n;
    }
    // Offsets of line i. Dimension 0 runs fastest.
    void offsets(int64_t i, int64_t* from, int64_t* to) const {
      *from = *to = 0;
      for (int d = 0; d < dims; d++) {
        const int64_t k = i % extent[d];
        i /= extent[d];
        *from += k * in[d], *to += k * out[d];
      }
    }
    int64_t inner() const { return dims ? extent[0] : 1; }  // lines i .. with the same outer indices have constant distances
    int64_t inner_in() const { return dims ? in[0] : 0; }
    int64_t inner_out() const { return dims ? out[0] : 0; }
  };
  Lines lines_except(int axis, const Layout& in, const Layout& out, int64_t batch, int64_t width) const {
    Lines l;
    for (int a = rank_ - 1; a >= 0; a--) if (a != axis) l.add(a == rank_ - 1 ? width : n_[a], in.stride[a], out.stride[a]);
    l.add(batch, in.dist, out.dist);
    return l;
  }

  // Whether input and output can be the same memory. A real array then has rows of 2 (n / 2 + 1) numbers, as cuFFT requires.
  bool layouts_match() const {
    const int last = rank_ - 1;
    const bool one = batch_ == 1;
    if (kind_ == Kind::Complex) return in_.stride[last] == out_.stride[last] && (one || in_.dist == out_.dist);
    const Layout &real = kind_ == Kind::RealToComplex ? in_ : out_, &complex = kind_ == Kind::RealToComplex ? out_ : in_;
    return real.stride[last] == 1 && complex.stride[last] == 1 && (one || real.dist == 2 * complex.dist);
  }

  void make_axis(int a, bool last) {
    const size_t n = size_t(n_[a]);
    int64_t others = batch_;
    for (int i = 0; i < rank_; i++) if (i != a && n_[i] > 0) others *= n_[i];
    size_t n1, n2;
    const bool few_lines = kind_ == Kind::Complex && rank_ == 1 && others < L / 2 && n >= size_t(4 * L);
    if ((n > kLongest || few_lines) && largest_prime_factor(n) <= 13 && FourStep<T>::factor(n, &n1, &n2)) axes_[a].long_line = std::make_unique<FourStep<T>>(n1, n2);
    else axes_[a].line = std::make_unique<Line<T>>(n);
  }

  double ns_per_line(int axis) const { return double(n_[axis]) * std::log2(double(n_[axis]) + 1) * kNsPerElementStep; }

  void complex_axis(Run& run, const Buffers& b, int axis, const T* in, const Layout& li, T* out, const Layout& lo, int64_t batch, bool swap, int64_t width) const {
    const Lines lines = lines_except(axis, li, lo, batch, width);
    if (const FourStep<T>* f = axes_[axis].long_line.get()) {
      for (int64_t i = 0; i < lines.count; i++) {
        int64_t from, to;
        lines.offsets(i, &from, &to);
        f->transform(run, in + 2 * from, li.stride[axis], out + 2 * to, lo.stride[axis], swap, b.temporary, b.work, work_);
      }
      return;
    }
    const Line<T>& line = *axes_[axis].line;
    const FftKernels<T>& k = fft_kernels<T>();
    const int64_t inner = lines.inner(), groups = int64_t(div_ceil(size_t(inner), L)), outer = lines.count / inner;
    run.blocks(size_t(groups * outer), ns_per_line(axis) * L, [&](size_t g, uint32_t slot) {
      const int64_t first = int64_t(g) % groups * L;
      const int lanes = int(std::min<int64_t>(L, inner - first));
      int64_t from, to;
      lines.offsets(int64_t(g) / groups * inner + first, &from, &to);
      T* columns = align_up<T>(b.work + run.index_of(slot) * work_);
      k.load(in + 2 * from, li.stride[axis], lines.inner_in(), lanes, line.length(), swap, columns);
      const T* spectrum = line.transform(columns);
      k.store(spectrum, line.length(), swap, out + 2 * to, lo.stride[axis], lines.inner_out(), lanes);
    });
  }
  // Calls f(first line, lines, slot) for groups of up to `2 L` lines of the last axis.
  template <class F> void real_groups(Run& run, int64_t lines, F&& f) const {
    run.blocks(div_ceil(size_t(lines), 2 * L), ns_per_line(rank_ - 1) * L, [&](size_t g, uint32_t slot) {
      const int64_t first = int64_t(g) * 2 * L;
      f(first, int(std::min<int64_t>(2 * L, lines - first)), run.index_of(slot));
    });
  }

  void real_to_complex(Run& run, const Buffers& b, const T* in, const Layout& li, T* out) const {
    const int axis = rank_ - 1;
    const int64_t n = n_[axis], si = li.stride[axis], so = out_.stride[axis];
    const Lines lines = lines_except(axis, li, out_, batch_, 1);
    if (const FourStep<T>* f = axes_[axis].long_line.get()) {
      for (int64_t i = 0; i < lines.count; i++) {  // one at a time, as complex numbers
        int64_t from, to;
        lines.offsets(i, &from, &to);
        run.blocks(1, 0, [&](size_t, uint32_t) { for (int64_t j = 0; j < n; j++) b.long_real[2 * j] = in[from + j * si], b.long_real[2 * j + 1] = 0; });
        f->transform(run, b.long_real, 1, b.long_real, 1, false, b.temporary, b.work, work_);
        run.blocks(1, 0, [&](size_t, uint32_t) {
          for (int64_t k = 0; k <= n / 2; k++) for (int part = 0; part < 2; part++) out[2 * (to + k * so) + part] = b.long_real[2 * k + part];
        });
      }
      return;
    }
    const Line<T>& line = *axes_[axis].line;
    real_groups(run, lines.count, [&](int64_t first, int count, size_t slot) {
      int64_t from[2 * L], to[2 * L];
      for (int l = 0; l < count; l++) lines.offsets(first + l, &from[l], &to[l]);
      T* columns = align_up<T>(b.work + slot * work_);
      for (int64_t j = 0; j < n; j++)  // line l is the real part of lane l, line l + L the imaginary part
        for (int l = 0; l < 2 * L; l++) columns[j * int64_t(kColumn) + l] = l < count ? in[from[l] + j * si] : T(0);
      const T* z = line.transform(columns);
      for (int64_t k = 0; k <= n / 2; k++) {
        const T *p = z + k * int64_t(kColumn), *q = z + (k ? n - k : 0) * int64_t(kColumn);
        for (int l = 0; l < std::min(count, L); l++) {
          T* y = out + 2 * (to[l] + k * so);
          y[0] = (p[l] + q[l]) * T(0.5);
          y[1] = (p[l + L] - q[l + L]) * T(0.5);
          if (l + L >= count) continue;
          y = out + 2 * (to[l + L] + k * so);
          y[0] = (p[l + L] + q[l + L]) * T(0.5);
          y[1] = (q[l] - p[l]) * T(0.5);
        }
      }
    });
  }

  // The imaginary parts of element 0 and, for even n, of element n / 2 are ignored.
  void complex_to_real(Run& run, const Buffers& b, const T* in, const Layout& li, T* out, const Layout& lo, int64_t batch) const {
    const int axis = rank_ - 1;
    const int64_t n = n_[axis], si = li.stride[axis], so = lo.stride[axis];
    const Lines lines = lines_except(axis, li, lo, batch, 1);
    auto ignores_imaginary = [&](int64_t k) { return k == 0 || 2 * k == n; };
    if (const FourStep<T>* f = axes_[axis].long_line.get()) {
      for (int64_t i = 0; i < lines.count; i++) {
        int64_t from, to;
        lines.offsets(i, &from, &to);
        run.blocks(1, 0, [&](size_t, uint32_t) {
          for (int64_t k = 0; k <= n / 2; k++) {
            const T *x = in + 2 * (from + k * si), re = x[0], im = ignores_imaginary(k) ? T(0) : x[1];
            b.long_real[2 * k] = re, b.long_real[2 * k + 1] = im;
            if (k && 2 * k != n) b.long_real[2 * (n - k)] = re, b.long_real[2 * (n - k) + 1] = -im;
          }
        });
        f->transform(run, b.long_real, 1, b.long_real, 1, true, b.temporary, b.work, work_);
        run.blocks(1, 0, [&](size_t, uint32_t) { for (int64_t j = 0; j < n; j++) out[to + j * so] = b.long_real[2 * j]; });
      }
      return;
    }
    const Line<T>& line = *axes_[axis].line;
    real_groups(run, lines.count, [&](int64_t first, int count, size_t slot) {
      int64_t from[2 * L], to[2 * L];
      for (int l = 0; l < count; l++) lines.offsets(first + l, &from[l], &to[l]);
      T* columns = align_up<T>(b.work + slot * work_);
      // z = a + i b with the spectra a, b of two real lines, completed by symmetry; real and imaginary parts exchanged for the inverse transform.
      for (int64_t k = 0; k <= n / 2; k++) {
        const bool real = ignores_imaginary(k);
        T *p = columns + k * int64_t(kColumn), *q = columns + (k ? n - k : 0) * int64_t(kColumn);
        for (int l = 0; l < L; l++) {
          T are = 0, aim = 0, bre = 0, bim = 0;
          if (l < count) are = in[2 * (from[l] + k * si)], aim = real ? T(0) : in[2 * (from[l] + k * si) + 1];
          if (l + L < count) bre = in[2 * (from[l + L] + k * si)], bim = real ? T(0) : in[2 * (from[l + L] + k * si) + 1];
          p[l + L] = are - bim, p[l] = aim + bre;
          if (!real) q[l + L] = are + bim, q[l] = bre - aim;
        }
      }
      const T* x = line.transform(columns);
      for (int64_t j = 0; j < n; j++)
        for (int l = 0; l < count; l++) out[to[l] + j * so] = x[j * int64_t(kColumn) + (l < L ? l + L : l - L)];
    });
  }

  int rank_;
  int64_t batch_, n_[kMaxRank] = {};
  Kind kind_;
  Layout in_ = {}, out_ = {}, packed_ = {}, real_in_place_ = {};
  Axis axes_[kMaxRank];
  size_t work_ = 0, temporary_ = 0, long_real_ = 0, intermediate_ = 0;
  int64_t group_ = 1;  // transforms of the batch that share the intermediate array of a multi-dimensional C2R
};

}  // namespace

gwResult fft_plan(FftPlan** out, uint32_t rank, const int64_t* n, FftType type, int64_t istride, int64_t idist, int64_t ostride, int64_t odist, int64_t batch) {
  if (!out || !n || rank == 0 || batch < 1 || istride < 1 || ostride < 1 || type > FftType::Z2D) return GW_ERROR_INVALID_VALUE;
  if (rank > kMaxRank) return GW_ERROR_NOT_SUPPORTED;
  constexpr int64_t kMaxLength = int64_t(1) << 26;  // = kLongest^2
  for (uint32_t a = 0; a < rank; a++) {
    if (n[a] < 1) return GW_ERROR_INVALID_VALUE;
    if (n[a] > kMaxLength) return GW_ERROR_NOT_SUPPORTED;
  }
  try {
    const bool is_double = type >= FftType::Z2Z;
    if (is_double) *out = new TypedPlan<double>(int(rank), n, type, istride, idist, ostride, odist, batch);
    else *out = new TypedPlan<float>(int(rank), n, type, istride, idist, ostride, odist, batch);
  } catch (const std::bad_alloc&) {
    return GW_ERROR_OUT_OF_MEMORY;
  }
  return GW_OK;
}
void fft_destroy(FftPlan* p) { delete p; }
size_t fft_scratch(const FftPlan* p) { return p ? p->scratch() : 0; }
gwResult fft_exec(const Ctx& c, const FftPlan* p, const void* in, void* out, bool inverse) { return p ? p->execute(c, in, out, inverse) : GW_ERROR_INVALID_VALUE; }

}  // namespace gw::prim
