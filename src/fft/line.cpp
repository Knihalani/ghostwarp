#include "fft/line.h"
#include "fft/tune.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

namespace gw::fft {
namespace {

size_t up64(size_t n) { return (n + 63) & ~size_t(63); }
std::string join(const std::vector<int>& v) { std::string s; for (int r : v) s += (s.empty() ? "" : "x") + std::to_string(r); return s; }

class RowLine final : public Line {
 public:
  RowLine(Blob& b, int64_t n, const LineOptions& o, const LineChoice& c) : row_(b, n, {o.dbl, o.inverse, c.radices, o.nt, c.prefetch}), rad_(c.radices) {}
  void resolve(const Blob& b) override { row_.resolve(b); }
  size_t scratch() const override { return row_.tmp_bytes(); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s, bool stream) const override { row_.run(in, out, s, stream); }
  std::string name() const override { return "row " + join(rad_); }

 private:
  Row row_;
  std::vector<int> rad_;
};

class ShortLine final : public Line {
 public:
  ShortLine(Blob& b, int64_t n, const LineOptions& o) : short_(b, n, o.dbl, o.inverse) {}
  void resolve(const Blob& b) override { short_.resolve(b); }
  size_t scratch() const override { return 0; }
  void run(const uint8_t* in, uint8_t* out, uint8_t*, bool) const override { short_.run(in, out); }
  std::string name() const override { return "registers"; }

 private:
  Short short_;
};
class BigLine final : public Line {
 public:
  BigLine(Blob& b, int64_t n, const LineOptions& o, const BigChoice& c) : big_(b, n, {o.dbl, o.inverse, c.a, c.b, false, o.nt}), c_(c) {}
  void resolve(const Blob& b) override { big_.resolve(b); }
  size_t scratch() const override { return big_.tmp_bytes() + big_.buf_bytes(); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s, bool) const override { big_.run(in, out, s); }
  std::string name() const override { return "tiles " + join(c_.a) + " | " + join(c_.b); }

 private:
  Big big_;
  BigChoice c_;
};

// ---------------------------------------------------------------- portable implementation: Stockham, any prime factor, plain C++

template <class T> class PortableLine final : public Line {
 public:
  using C = std::complex<T>;
  PortableLine(int64_t n, bool inverse) : n_(n), sign_(inverse ? 1 : -1) {
    int64_t m = n;
    for (int64_t p = 4; m > 1;) {
      if (m % p == 0) { f_.push_back(p); m /= p; }
      else if (p == 4) p = 2; else if (p == 2) p = 3; else { p += 2; if (p * p > m) p = m; }
    }
    int64_t s = 1;
    for (int64_t r : f_) {
      tw_.emplace_back();
      for (int64_t k = 0; k < s; k++) for (int64_t j = 0; j < r; j++) tw_.back().push_back(root(j * k, s * r));
      wr_.emplace_back();
      for (int64_t j = 0; j < r; j++) wr_.back().push_back(root(j, r));
      s *= r;
    }
  }
  size_t scratch() const override { return 2 * up64(size_t(n_) * sizeof(C)); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s0, bool) const override {
    C* buf[2] = {reinterpret_cast<C*>(s0), reinterpret_cast<C*>(s0 + up64(size_t(n_) * sizeof(C)))};
    const C* x = reinterpret_cast<const C*>(in);
    if (f_.empty()) { if (in != out) memcpy(out, in, sizeof(C)); return; }
    int64_t s = 1;
    for (size_t t = 0; t < f_.size(); t++) {
      const int64_t r = f_[t], m = n_ / (s * r), leg = n_ / r;
      C* y = buf[t & 1];
      const C *tw = tw_[t].data(), *wr = wr_[t].data();
      for (int64_t q = 0; q < m; q++)
        for (int64_t k = 0; k < s; k++) {
          const C *a = x + k + s * q, *w = tw + k * r;
          C* b = y + k + s * r * q;
          if (r == 2) { C u = a[0], v = mul(a[leg], w[1]); b[0] = u + v; b[s] = u - v; }
          else if (r == 4) {
            C u0 = a[0], u1 = mul(a[leg], w[1]), u2 = mul(a[2 * leg], w[2]), u3 = mul(a[3 * leg], w[3]);
            C p = u0 + u2, d = u0 - u2, e = u1 + u3, g = u1 - u3, ig = sign_ < 0 ? C(g.imag(), -g.real()) : C(-g.imag(), g.real());
            b[0] = p + e; b[s] = d + ig; b[2 * s] = p - e; b[3 * s] = d - ig;
          } else
            for (int64_t o = 0; o < r; o++) {
              C acc = a[0];
              for (int64_t j = 1; j < r; j++) acc += mul(mul(a[j * leg], w[j]), wr[j * o % r]);
              b[s * o] = acc;
            }
        }
      x = y; s *= r;
    }
    memcpy(out, x, size_t(n_) * sizeof(C));
  }
  std::string name() const override { return "portable"; }

 private:
  static C mul(C a, C b) { return {a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real()}; }
  C root(int64_t j, int64_t n) const {
    const long double w = 2 * 3.14159265358979323846264338327950288L * (long double)(j % n) / (long double)n;
    return C(T(cosl(w)), T(sign_ * sinl(w)));
  }
  int64_t n_;
  int sign_;
  std::vector<int64_t> f_;
  std::vector<std::vector<C>> tw_, wr_;
};

// ---------------------------------------------------------------- Bluestein: x[j] w[j] convolved with conj(w), w[j] = exp(sign pi i j^2 / n)

template <class T> class ChirpLine final : public Line {
 public:
  using C = std::complex<T>;
  ChirpLine(Blob& b, int64_t n, const LineOptions& o) : n_(n) {
    double cost = 1e300;
    for (int64_t m = (2 * n - 1 + 63) & ~int64_t(63); m <= std::max<int64_t>(64, 3 * n + 64); m += 64) {
      int64_t r = m;
      for (int p : {2, 3, 5}) while (r % p == 0) r /= p;
      if (r != 1) continue;
      const double c = plan_cost(m, o.dbl);
      if (c < cost) { cost = c; m_ = m; }
    }
    LineOptions c = o;
    c.radices.clear();
    c.nt = false;
    c.inverse = false; fwd_ = make_complex_line(b, m_, c);
    c.inverse = true; inv_ = make_complex_line(b, m_, c);
    code_off_ = b.add_code(emit_product(o.dbl));
    // The spectrum of the chirp in double precision; the errors of the portable transform are far below those of the rest for float, and equal in kind for double.
    std::vector<std::complex<double>> w(static_cast<size_t>(n)), h(static_cast<size_t>(m_)), H(static_cast<size_t>(m_));
    for (int64_t j = 0; j < n; j++) {
      const long double a = 3.14159265358979323846264338327950288L * (long double)(int64_t(__int128(j) * j % (2 * n))) / (long double)n * (o.inverse ? 1 : -1);
      w[size_t(j)] = {double(cosl(a)), double(sinl(a))};
      const std::complex<double> v(double(cosl(a) / (long double)m_), double(-sinl(a) / (long double)m_));
      h[size_t(j)] = v;
      if (j) h[size_t(m_ - j)] = v;
    }
    auto p = make_portable_line(m_, true, false);
    std::vector<uint8_t> s(p->scratch() + 64);
    p->run(reinterpret_cast<const uint8_t*>(h.data()), reinterpret_cast<uint8_t*>(H.data()), reinterpret_cast<uint8_t*>(up64(reinterpret_cast<size_t>(s.data()))));
    w_off_ = b.add_table(product_table(w));
    h_off_ = b.add_table(product_table(H));
  }
  void resolve(const Blob& b) override {
    fwd_->resolve(b); inv_->resolve(b);
    mul_ = reinterpret_cast<ProductFn>(reinterpret_cast<uintptr_t>(b.code_at(code_off_)));
    w_ = b.table_at(w_off_); h_ = b.table_at(h_off_);
  }
  size_t scratch() const override { return 2 * buffer() + std::max(fwd_->scratch(), inv_->scratch()); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s, bool) const override {
    uint8_t *x = s, *y = s + buffer(), *rest = s + 2 * buffer();
    const size_t bytes = size_t(n_) * sizeof(C), total = size_t(m_) * sizeof(C);
    product(in, x, w_, bytes);
    memset(x + bytes, 0, total - bytes);
    fwd_->run(x, y, rest);
    mul_(y, y, h_, int64_t((total + kProductBlock - 1) / kProductBlock));
    inv_->run(y, x, rest);
    product(x, out, w_, bytes);
  }
  std::string name() const override { return "bluestein " + std::to_string(m_) + " (" + fwd_->name() + ")"; }

 private:
  int64_t n_, m_ = 0;
  std::unique_ptr<Line> fwd_, inv_;
  size_t code_off_, w_off_, h_off_;
  ProductFn mul_ = nullptr;
  const uint8_t *w_ = nullptr, *h_ = nullptr;

  size_t buffer() const { return up64(size_t(m_) * sizeof(C)) + kProductBlock + 64; }
  // Whole blocks directly, the rest through a zero-padded block, so that nothing outside the arrays is touched.
  void product(const uint8_t* x, uint8_t* y, const uint8_t* w, size_t bytes) const {
    const size_t whole = bytes / kProductBlock, rest = bytes % kProductBlock;
    if (whole) mul_(x, y, w, int64_t(whole));
    if (!rest) return;
    alignas(64) uint8_t t[kProductBlock] = {};
    memcpy(t, x + whole * kProductBlock, rest);
    mul_(t, t, w + whole * 2 * kProductBlock, 1);
    memcpy(y + whole * kProductBlock, t, rest);
  }
  // Vectors (re re, ..), (im im, ..) in turn, padded to whole blocks.
  static std::vector<uint8_t> product_table(const std::vector<std::complex<double>>& v) {
    const size_t per = 64 / sizeof(C), n = (v.size() * sizeof(C) + kProductBlock - 1) / kProductBlock * (kProductBlock / sizeof(C));
    std::vector<T> t(4 * n);
    for (size_t i = 0; i < v.size(); i++) {
      const size_t at = i / per * 4 * per + 2 * (i % per);
      t[at] = t[at + 1] = T(v[i].real());
      t[at + 2 * per] = t[at + 2 * per + 1] = T(v[i].imag());
    }
    const uint8_t* p = reinterpret_cast<const uint8_t*>(t.data());
    return {p, p + t.size() * sizeof(T)};
  }
};

// ---------------------------------------------------------------- real transforms

template <class T> class RealEven final : public Line {
 public:
  RealEven(Blob& b, int64_t n, const LineOptions& o) : h_(n / 2), inv_(o.inverse), step_(b, n / 2, o.dbl, o.inverse) {
    LineOptions c = o;
    line_ = make_complex_line(b, h_, c);
  }
  void resolve(const Blob& b) override { line_->resolve(b); step_.resolve(b); }
  size_t scratch() const override { return line_->scratch() + (inv_ ? up64(size_t(h_ + 1) * 2 * sizeof(T)) : 0); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s, bool stream) const override {
    if (!inv_) {
      line_->run(in, out, s);
      T* z = reinterpret_cast<T*>(out);
      z[2 * h_] = z[0]; z[2 * h_ + 1] = z[1];
      step_.run(0, step_.blocks(), out, out);
    } else {
      step_.run(0, step_.blocks(), in, s);
      line_->run(s, out, s + up64(size_t(h_ + 1) * 2 * sizeof(T)), stream);
    }
  }
  std::string name() const override { return "real via " + line_->name(); }

 private:
  int64_t h_;
  bool inv_;
  RealStep step_;
  std::unique_ptr<Line> line_;
};

template <class T> class RealAny final : public Line {   // a complex transform of n points with zero imaginary parts: odd and tiny lengths
 public:
  RealAny(Blob& b, int64_t n, const LineOptions& o) : n_(n), inv_(o.inverse), line_(make_complex_line(b, n, o)) {}
  void resolve(const Blob& b) override { line_->resolve(b); }
  size_t scratch() const override { return line_->scratch() + up64(size_t(n_) * 2 * sizeof(T)); }
  void run(const uint8_t* in, uint8_t* out, uint8_t* s, bool stream) const override {
    T* z = reinterpret_cast<T*>(s);
    uint8_t* rest = s + up64(size_t(n_) * 2 * sizeof(T));
    const T* x = reinterpret_cast<const T*>(in);
    if (!inv_) {
      for (int64_t i = 0; i < n_; i++) { z[2 * i] = x[i]; z[2 * i + 1] = 0; }
      line_->run(s, s, rest);
      memcpy(out, z, size_t(n_ / 2 + 1) * 2 * sizeof(T));
    } else {
      memcpy(z, x, size_t(n_ / 2 + 1) * 2 * sizeof(T));
      z[1] = 0;
      for (int64_t i = n_ / 2 + 1; i < n_; i++) { z[2 * i] = z[2 * (n_ - i)]; z[2 * i + 1] = -z[2 * (n_ - i) + 1]; }
      if (n_ % 2 == 0) z[n_ + 1] = 0;
      line_->run(s, s, rest);
      T* y = reinterpret_cast<T*>(out);
      for (int64_t i = 0; i < n_; i++) y[i] = z[2 * i];
    }
  }
  std::string name() const override { return "real as complex, " + line_->name(); }

 private:
  int64_t n_;
  bool inv_;
  std::unique_ptr<Line> line_;
};

}  // namespace

RealStep::RealStep(Blob& b, int64_t h, bool dbl, bool c2r) : h_(h), cx_(dbl ? 16 : 8) {
  const int W = vector_lanes(dbl);
  blocks_ = real_blocks(h, W);
  PassCode c = emit_real_pass(dbl, W, c2r, h);
  code_off_ = b.add_code(c.code);
  cst_off_ = b.add_table(c.pool);
  std::vector<uint8_t>& t = b.table(&tw_off_);
  Roots rt(2 * h);
  for (int64_t k = 0; k < blocks_; k++) append_vector_slots(t, c.slots, rt, 2 * h, dbl, k * W);
  row_ = int64_t(c.slots.size()) * 64;
}
void RealStep::resolve(const Blob& b) {
  fn_ = reinterpret_cast<RealFn>(reinterpret_cast<uintptr_t>(b.code_at(code_off_)));
  tw_ = b.table_at(tw_off_);
  cst_ = b.table_at(cst_off_);
}
void RealStep::run(int64_t b, int64_t e, const uint8_t* in, uint8_t* out) const {
  const int64_t W = 128 / cx_;
  if (b < e) fn_(in + b * 128, out + b * 128, tw_ + b * row_, cst_, e - b, (h_ - W + 1 - 2 * b * W) * cx_, e == blocks_);
}

std::unique_ptr<Line> make_portable_line(int64_t n, bool dbl, bool inverse) {
  if (dbl) return std::make_unique<PortableLine<double>>(n, inverse);
  return std::make_unique<PortableLine<float>>(n, inverse);
}
std::unique_ptr<Line> make_complex_line(Blob& b, int64_t n, const LineOptions& o) {
  if (o.portable) return make_portable_line(n, o.dbl, o.inverse);
  if (!smooth(n)) {
    if (o.dbl) return std::make_unique<ChirpLine<double>>(b, n, o);
    return std::make_unique<ChirpLine<float>>(b, n, o);
  }
  const LineChoice c = o.radices.empty() ? choose_line(n, o.dbl, o.measure) : LineChoice{o.radices, 0, {}, false};
  if (!c.possible()) return make_portable_line(n, o.dbl, o.inverse);  // more than four passes of at most 64
  if (c.in_registers) return std::make_unique<ShortLine>(b, n, o);
  if (!c.big.a.empty()) return std::make_unique<BigLine>(b, n, o, c.big);
  return std::make_unique<RowLine>(b, n, o, c);
}
std::unique_ptr<Line> make_real_line(Blob& b, int64_t n, const LineOptions& o) {
  if (!o.portable && n % 2 == 0 && n / 2 + 1 >= vector_lanes(o.dbl)) {
    if (o.dbl) return std::make_unique<RealEven<double>>(b, n, o);
    return std::make_unique<RealEven<float>>(b, n, o);
  }
  if (o.dbl) return std::make_unique<RealAny<double>>(b, n, o);
  return std::make_unique<RealAny<float>>(b, n, o);
}

}  // namespace gw::fft
