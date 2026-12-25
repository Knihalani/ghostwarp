// Trigonometric sums  sum_k [u(k) or v(k)] * [cos or sin](c i k + a i + b k + d)  ->  FFT or chirp-z transform.
//
// The angle is read off the kernel as a polynomial over the reals, so forward and inverse transforms, real input, zero padding, half-sample shifts (DCT), zoomed
// frequency ranges and power spectra are all the same case. If the step c is not a whole fraction of a turn, the chirp-z transform runs with the kernel's own
// constant.
#include <math.h>
#include <string.h>

#include <array>
#include <atomic>
#include <mutex>
#include <numbers>

#include "ghostwarp/prim.h"
#include "lift/program.h"
#include "lift/real.h"

namespace gw::lift {
namespace {

constexpr long double kTurn = 2 * std::numbers::pi_v<long double>;

// ---- reading the kernel --------------------------------------------------------------------------------------------------------------------------

struct Angle {                        // radians: ik * i * k + i * i + k * k + one
  long double ik = 0, i = 0, k = 0, one = 0;
  bool reduced = false;               // the kernel reduces the integer product modulo the period, so the error of its constant does not grow
  bool operator==(const Angle& o) const { return ik == o.ik && i == o.i && k == o.k && one == o.one; }
  Angle operator-() const { return {-ik, -i, -k, -one, reduced}; }
};
// One accumulation in the basis C_u, S_u, C_v, S_v: cosine and sine sums of the two inputs.
struct Combination {
  long double c[4] = {};
};
struct Sums {
  int64_t rounds = 0;
  int axis = 0;                       // counter of the output index i
  int k = 0;                          // common summation index
  E u = nullptr, v = nullptr;         // inputs; v is null for real input
  Angle angle;
  bool has_angle = false;
  long double slack = 0;              // how far a "turn" of the kernel is from a real turn, relatively
  std::vector<Combination> values;    // per accumulation
};
bool near(long double a, long double b, long double scale) { return fabsl(a - b) <= 1e-7L * fabsl(scale); }

// Splits the argument of a sine or cosine. Terms with a floor division are whole turns that the kernel subtracts; they are dropped.
bool parse_angle(const RealPoly& p, int i, int k, Angle& a, long double& slack) {
  using Factors = std::map<int, int>;
  for (const auto& [factors, c] : p.terms) {
    if (factors.empty()) a.one = c;
    else if (factors == Factors{{i, 1}}) a.i = c;
    else if (factors == Factors{{k, 1}}) a.k = c;
    else if (factors == Factors{{i, 1}, {k, 1}}) a.ik = c;
    else if (factors.size() == 1 && factors.begin()->second == 1 && factors.begin()->first < Real::kAtoms &&
             symbol_info(factors.begin()->first).k == SymbolKind::Quotient) {
      const long double turns = c / kTurn, whole = roundl(turns);
      if (whole == 0 || fabsl(turns - whole) > 1e-6L * fabsl(whole)) return false;
      if (!range(symbol(factors.begin()->first)).known()) return false;
      slack = std::max(slack, fabsl(turns / whole - 1));
      a.reduced = true;
    } else {
      return false;
    }
  }
  return a.ik != 0;
}
bool is_trigonometric(E e) { return e->k == Kind::Op && (e->op == Op::Sin || e->op == Op::Cos); }

// One accumulation as a combination of the four sums.
bool read_sum(E sum, const std::vector<Axis>& dims, Real& real, Sums& s) {
  if (sum->k != Kind::Fold || sum->ty != Ty::F32 || sum->a[0]->k != Kind::FloatConst || sum->a[0]->c != 0) return false;
  if (sum->steps.size() != 1 || !sum->steps[0].loop || !sum->steps[0].T.is_constant()) return false;
  const int64_t rounds = sum->steps[0].T.constant_term();
  if (s.rounds && s.rounds != rounds) return false;
  if (!s.k) s.k = new_symbol(SymbolKind::Free, "k", 0, rounds - 1);
  s.rounds = rounds;
  Substitution to_common;
  to_common.symbols[sum->steps[0].counter] = symbol(s.k);
  std::vector<Step> body;
  for (const Step& n : sum->steps[0].body) body.push_back(substitute(n, to_common));
  Combination result;
  for (const auto& [factors, c] : real.sum_of(body).terms) {
    const Real::Atom* wave = nullptr;
    E input = nullptr;
    if (factors.size() != 2) return false;
    for (const auto& [f, exponent] : factors) {
      if (exponent != 1 || f < Real::kAtoms) return false;
      const Real::Atom& a = real.atom(f);
      if (a.kind == Real::Sin || a.kind == Real::Cos) wave = &a;
      else if (a.kind == Real::Opaque && a.e->k == Kind::Load && a.e->ty == Ty::F32) input = a.e;
      else return false;
    }
    if (!wave || !input) return false;
    if (!s.axis)  // the output axis is the one that is multiplied with k inside the angle
      for (const auto& t : wave->arg.terms)
        for (const Axis& d : dims)
          if (t.first.size() == 2 && t.first.count(d.counter) && t.first.count(s.k)) s.axis = d.counter;
    if (!s.axis) return false;
    Angle a;
    if (!parse_angle(wave->arg, s.axis, s.k, a, s.slack)) return false;
    if (!s.has_angle) s.angle = a, s.has_angle = true;
    const bool mirrored = !(a == s.angle);
    if (mirrored && !(a == -s.angle)) return false;
    size_t which;
    if (!s.u || input == s.u) s.u = input, which = 0;
    else if (!s.v || input == s.v) s.v = input, which = 2;
    else return false;
    const bool sine = wave->kind == Real::Sin;
    result.c[which + sine] += sine && mirrored ? -c : c;
  }
  s.values.push_back(result);
  return true;
}
// Are all accumulations real or imaginary parts of sum (u + i v) exp(i sign angle)?   Re = C_u - sign S_v,  Im = sign S_u + C_v
bool is_one_transform(const Sums& s, int sign) {
  for (const Combination& x : s.values) {
    const auto& c = x.c;
    const bool re = c[0] != 0 && near(c[1], 0, c[0]) && near(c[2], 0, c[0]) && near(c[3], s.v ? -sign * c[0] : 0, c[0]);
    const bool im = c[1] != 0 && near(c[0], 0, c[1]) && near(c[3], 0, c[1]) && near(c[2], s.v ? sign * c[1] : 0, c[1]);
    if (!re && !im) return false;
  }
  return true;
}

// ---- transforms ----------------------------------------------------------------------------------------------------------------------------------

struct Complex { float re, im; };
Complex operator*(Complex a, Complex b) { return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re}; }
Complex unit(long double radians) { return {float(cosl(remainderl(radians, kTurn))), float(sinl(remainderl(radians, kTurn)))}; }

struct FftDeleter { void operator()(prim::FftPlan* p) const { prim::fft_destroy(p); } };
using FftHandle = std::unique_ptr<prim::FftPlan, FftDeleter>;
FftHandle make_fft(int64_t n) {
  prim::FftPlan* p = nullptr;
  if (prim::fft_plan(&p, 1, &n, prim::FftType::C2C, 1, n, 1, n, 1) != GW_OK) return nullptr;
  return FftHandle(p);
}

// y[j] = sum_{k < K} x[k] exp(i sign (ik j k + b k + a j + d)), j < M. Immutable after construction, except for the spectrum, which the first run computes: a plan may
// be made on the compile thread, which must not open regions.
class Transform {
 public:
  Transform(int64_t K, int64_t M, const Angle& a, int sign, int64_t period) : chirp_(period == 0) {
    const long double s = sign, half = s * a.ik / 2;
    inverse_ = s * a.ik > 0;
    size_ = period;
    if (chirp_)  // j k = (j^2 + k^2 - (j - k)^2) / 2 turns the sum into a convolution
      for (size_ = 64; size_ < K + M - 1;) size_ *= 2;
    const auto square = [&](int64_t q) { return chirp_ ? half * (long double)(q) * (long double)(q) : 0.0L; };
    for (int64_t k = 0; k < K; k++) before_.push_back(unit(square(k) + s * a.k * (long double)k));
    for (int64_t j = 0; j < M; j++) after_.push_back(unit(square(j) + s * (a.i * (long double)j + a.one)));
    if (chirp_) {
      filter_.assign(size_t(size_), Complex{0, 0});
      for (int64_t q = 0; q < std::max(K, M); q++) {
        const Complex c = unit(-square(q));
        if (q < M) filter_[size_t(q)] = c;
        if (q && q < K) filter_[size_t(size_ - q)] = c;
      }
    }
    fft_ = make_fft(size_);
    if (!fft_) refuse("an FFT that module prim does not support");
    scratch_bytes_ = prim::fft_scratch(fft_.get());
  }
  int64_t size() const { return size_; }
  size_t scratch_bytes() const { return scratch_bytes_; }
  Complex before(int64_t k) const { return before_[size_t(k)]; }
  Complex after(int64_t j) const { return after_[size_t(j)]; }

  // Outside regions, once per launch.
  gwResult prepare(void* scratch) const {
    if (!chirp_) return GW_OK;
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!spectrum_.empty()) return GW_OK;
    std::vector<Complex> s(filter_.size());
    const gwResult r = prim::fft_exec({scratch, scratch_bytes_, 0}, fft_.get(), filter_.data(), s.data(), false);
    if (r != GW_OK) return r;
    for (Complex& c : s) c.re /= float(size_), c.im /= float(size_);
    spectrum_ = std::move(s);
    return GW_OK;
  }
  // z: size() values, holding x[k] * before(k) and zeros. The result, up to after(j), is in the returned one of the two buffers.
  gwResult run(Complex* z, Complex* other, void* scratch, const Complex** result) const {
    const prim::Ctx c{scratch, scratch_bytes_, 0};
    *result = other;
    if (!chirp_) return prim::fft_exec(c, fft_.get(), z, other, inverse_);
    const gwResult r = prim::fft_exec(c, fft_.get(), z, other, false);
    if (r != GW_OK) return r;
    for (int64_t q = 0; q < size_; q++) other[q] = other[q] * spectrum_[size_t(q)];
    *result = z;
    return prim::fft_exec(c, fft_.get(), other, z, true);
  }

 private:
  int64_t size_ = 0;
  bool chirp_, inverse_ = false;
  std::vector<Complex> before_, after_, filter_;
  FftHandle fft_;
  size_t scratch_bytes_ = 0;
  mutable std::mutex mutex_;
  mutable std::vector<Complex> spectrum_;
};

struct Input {
  int slot;
  int64_t at, step;
  Offsets batch;
};
struct Output {
  int slot;
  int64_t at, step;
  Offsets batch;
  std::shared_ptr<Program> program;   // the stored value as a function of the accumulations
  std::shared_ptr<std::vector<Program::Run>> runs;
  int result;
};
struct Dft {
  int64_t K = 0, M = 0, batches = 1;
  std::vector<Input> in;              // real and, if there are two, imaginary part
  std::vector<Output> out;
  std::shared_ptr<Transform> transform[2];  // with exp(+i angle) and exp(-i angle); null if not needed
  std::vector<std::array<float, 4>> weights;  // accumulation = weights . (Re X+, Im X+, Re X-, Im X-)
  Points points{std::vector<Axis>{}};
  uint32_t mxcsr = 0;

  int64_t complex_values() const {    // of memory per transform that runs: two buffers for each sign
    int64_t n = 0;
    for (const auto& t : transform) n += t ? 2 * t->size() : 0;
    return n;
  }
  size_t scratch_bytes() const {
    size_t n = 0;
    for (const auto& t : transform) n = std::max(n, t ? t->scratch_bytes() : 0);
    return (n + 63) / 64 * 64;
  }
};
void gather(const Dft& d, const Pointers& p, int64_t batch, Complex* buffer) {
  const auto at = [&](const Input& x) { return p(x.slot) + x.at + x.batch.at(batch); };
  const char *re = at(d.in[0]), *im = d.in.size() > 1 ? at(d.in[1]) : nullptr;
  for (const auto& t : d.transform) {
    if (!t) continue;
    for (int64_t k = 0; k < d.K; k++) {
      Complex z{0, 0};
      memcpy(&z.re, re + k * d.in[0].step, 4);
      if (im) memcpy(&z.im, im + k * d.in[1].step, 4);
      buffer[k] = z * t->before(k);
    }
    std::fill(buffer + d.K, buffer + t->size(), Complex{0, 0});
    buffer += 2 * t->size();
  }
}
gwResult execute(const Dft& d, Complex* buffer, void* scratch, const Complex* (&result)[2]) {
  for (int s = 0; s < 2; s++) {
    if (!d.transform[s]) continue;
    const int64_t n = d.transform[s]->size();
    const gwResult r = d.transform[s]->run(buffer, buffer + n, scratch, &result[s]);
    if (r != GW_OK) return r;
    buffer += 2 * n;
  }
  return GW_OK;
}
// Outputs [begin, end) of one batch member; begin is a multiple of kBlock.
void finish(const Dft& d, const Pointers& p, int64_t batch, const Complex* const (&result)[2], int64_t begin, int64_t end, uint32_t slot) {
  constexpr size_t kMostSums = 8;
  alignas(64) float values[kMostSums][kPadded];
  const float* inputs[kMostSums];
  int64_t outer[kMostAxes];
  d.points.values(batch, outer);
  for (const Output& o : d.out) (*o.runs)[slot].bind(p, outer);
  for (int64_t i = begin; i < end; i += kBlock) {
    const int n = int(std::min<int64_t>(kBlock, end - i));
    for (size_t r = 0; r < d.weights.size(); r++) {
      std::fill_n(values[r], n, 0.0f);
      inputs[r] = values[r];
    }
    for (size_t s = 0; s < 2; s++) {
      if (!d.transform[s]) continue;
      for (int j = 0; j < n; j++) {
        const Complex x = result[s][i + j] * d.transform[s]->after(i + j);
        for (size_t r = 0; r < d.weights.size(); r++) values[r][j] += d.weights[r][2 * s] * x.re + d.weights[r][2 * s + 1] * x.im;
      }
    }
    for (const Output& o : d.out) {
      Program::Run& run = (*o.runs)[slot];
      run.block(i, n, inputs);
      char* const to = p(o.slot) + o.at + o.batch.at(batch) + i * o.step;
      const float* const from = run.reg(o.result);
      for (int j = 0; j < n; j++) memcpy(to + j * o.step, from + j, 4);
    }
  }
}
rt::Fault run_dft(const Dft& d, const Pointers& p) {
  const Workspace lead;                             // memory of its own: prim may use the scratch of the slots
  const bool one = d.batches == 1;
  const size_t values = size_t(d.complex_values()), scratch = d.scratch_bytes(), members = one ? 1 : rt::num_slots();
  const size_t bytes = (values * sizeof(Complex) + 63) / 64 * 64 + scratch;
  const std::unique_ptr<char[]> memory(new char[bytes * members + 64]);
  char* const aligned = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(memory.get()) + 63) & ~uintptr_t(63));
  const auto buffer = [&](size_t m) { return reinterpret_cast<Complex*>(aligned + m * bytes); };
  const auto scratch_of = [&](size_t m) { return aligned + (m + 1) * bytes - scratch; };
  for (const auto& t : d.transform)
    if (t)
      if (const gwResult r = t->prepare(scratch_of(0))) return rt::fault_trap(r);
  if (!one) {
    const int64_t chunks = std::min<int64_t>(d.batches, 4 * rt::num_slots());
    std::atomic<int> error{GW_OK};
    const rt::Fault f = parallel(chunks, d.mxcsr, [&](int64_t chunk, uint32_t slot) {
      for (int64_t b = d.batches * chunk / chunks; b < d.batches * (chunk + 1) / chunks; b++) {
        const Complex* result[2] = {};
        gather(d, p, b, buffer(slot));
        const gwResult r = execute(d, buffer(slot), scratch_of(slot), result);
        if (r == GW_OK) finish(d, p, b, result, 0, d.M, slot);
        else error.store(r, std::memory_order_relaxed);
      }
    });
    return f ? f : rt::fault_trap(gwResult(error.load()));
  }
  if (const rt::Fault f = parallel(1, d.mxcsr, [&](int64_t, uint32_t) { gather(d, p, 0, buffer(0)); })) return f;
  const Complex* result[2] = {};
  if (const gwResult r = execute(d, buffer(0), scratch_of(0), result)) return rt::fault_trap(r);
  const int64_t chunks = chunks_for(double(d.M) * 5, (d.M + kBlock - 1) / kBlock);
  return parallel(chunks, d.mxcsr, [&](int64_t chunk, uint32_t slot) {
    const Piece r = piece(d.M, kBlock, chunks, chunk);
    finish(d, p, 0, result, r.begin, r.end, slot);
  });
}

}  // namespace

bool match_dft(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  // A cheap test before the machinery for real numbers.
  bool trigonometric = false;
  for (const Store& n : stores) {
    if (n.kind != Effect::Set || n.ty != Ty::F32 || !n.guards.empty() || n.dims.empty() || n.dims.size() != stores[0].dims.size()) return false;
    trigonometric |= uses(n.val, no_symbol, is_trigonometric);
  }
  if (!trigonometric) return false;

  const std::vector<Axis> dims = stores[0].dims;
  std::vector<E> sums;
  for (Store& n : stores) {  // the same box: renames the axes of the other stores to those of the first
    Substitution s;
    for (size_t i = 0; i < dims.size(); i++) {
      if (n.dims[i].extent != dims[i].extent) return false;
      s.symbols[n.dims[i].counter] = symbol(dims[i].counter);
    }
    n.addr = substitute(n.addr, s);
    n.val = substitute(n.val, s);
    n.dims = dims;
    for (E e : folds_in(n.val))
      if (std::find(sums.begin(), sums.end(), e) == sums.end()) sums.push_back(e);
  }
  if (sums.empty() || sums.size() > 8) return false;
  Sums s;
  Real real;
  for (E e : sums)
    if (!read_sum(e, dims, real, s)) return false;
  if (!s.has_angle) return false;
  if (!terms.allow(GW_CONTRACT_SPECTRAL)) refuse("a Fourier sum; an FFT needs GW_CONTRACT_SPECTRAL");

  Dft d;
  std::vector<Axis> batch;
  for (const Axis& x : dims)
    if (x.counter == s.axis) d.M = x.extent;
    else batch.push_back(x);
  d.K = s.rounds;
  if (d.K < 8 || d.M < 2) return false;

  // Is the step a turn / n, up to the rounding of the constant?
  const Angle& a = s.angle;
  const long double turns = fabsl(a.ik) / kTurn;
  const int64_t n = turns > 1e-12L && turns < 1 ? int64_t(llroundl(1 / turns)) : 0;
  const long double error = n ? fabsl(turns * (long double)n - 1) : 1;
  const bool periodic = a.reduced ? error <= 1e-6L && s.slack <= 1e-6L : error <= 1.2e-7L;
  if (!a.reduced) {
    // Large angles have large rounding errors in the kernel itself. Beyond this its result has little to do with the sum it was written to compute.
    const long double largest = fabsl(a.ik) * (long double)(d.K - 1) * (long double)(d.M - 1) + fabsl(a.i) * (long double)(d.M - 1) +
                                fabsl(a.k) * (long double)(d.K - 1) + fabsl(a.one);
    if (largest * 0x1p-24L > 4e-3L) refuse("angles that are too large for fp32");
  }
  if (a.reduced && !periodic) refuse("an angle that is reduced modulo something else than a full turn");
  const bool plain_fft = periodic && n >= d.K && n >= d.M && n <= 4 * (d.K + d.M);

  // The usual pair (Re, Im) of one direction needs one transform of u + i v.
  const bool plus = !s.v || is_one_transform(s, 1), minus = !plus && is_one_transform(s, -1);
  if (plus || !minus) d.transform[0] = std::make_shared<Transform>(d.K, d.M, a, 1, plain_fft ? n : 0);
  if (!plus) d.transform[1] = std::make_shared<Transform>(d.K, d.M, a, -1, plain_fft ? n : 0);
  for (const Combination& x : s.values) {  // X+ = (C_u - S_v) + i (S_u + C_v),  X- = (C_u + S_v) + i (C_v - S_u)
    const auto& c = x.c;
    if (plus) d.weights.push_back({float(c[0]), float(c[1]), 0, 0});
    else if (minus) d.weights.push_back({0, 0, float(c[0]), float(-c[1])});
    else d.weights.push_back({float((c[0] - c[3]) / 2), float((c[1] + c[2]) / 2), float((c[0] + c[3]) / 2), float((c[2] - c[1]) / 2)});
  }

  std::vector<int> input_axes = counters_of(batch);
  input_axes.push_back(s.k);
  for (E e : {s.u, s.v}) {
    if (!e) continue;
    const LoadRef l = load_ref(e);
    if (!linear(l.addr, input_axes)) return false;
    d.in.push_back({l.slot, l.addr.constant_term(), stride(l.addr, s.k), Offsets(l.addr, batch)});
  }
  for (const Store& x : stores) {
    if (!linear(x.addr, counters_of(dims))) return false;
    const auto program = std::make_shared<Program>(s.axis, counters_of(batch));
    for (size_t i = 0; i < sums.size(); i++) program->bind_input(sums[i], int(i));
    const int result = program->add(x.val);
    d.out.push_back({x.slot, x.addr.constant_term(), stride(x.addr, s.axis), Offsets(x.addr, batch), program,
                     Program::runs(program), result});
  }
  d.batches = volume(batch);
  d.points = Points(batch);
  d.mxcsr = terms.mxcsr;

  plan.kind = plain_fft ? "dft.fft" : "dft.chirp-z";
  plan.detail = std::to_string(d.K) + " in, " + std::to_string(d.M) + " out" + (plain_fft ? ", period " + std::to_string(n) : ", step " + std::to_string(double(a.ik))) +
                (s.v ? "" : ", real input") + (d.batches > 1 ? ", batch of " + std::to_string(d.batches) : "");
  plan.used_contract |= GW_CONTRACT_SPECTRAL;
  double ns = double(d.K + d.M) * 8;
  for (const auto& t : d.transform)
    if (t) ns += (plain_fft ? 1 : 2) * double(t->size()) * (0.4 * log2(double(t->size())) + 4);
  plan.est_ns = d.batches > 1 ? shared_ns(ns * double(d.batches)) : ns;
  plan.run = [d = std::move(d)](const Pointers& p) { return run_dft(d, p); };
  return true;
}

}  // namespace gw::lift
