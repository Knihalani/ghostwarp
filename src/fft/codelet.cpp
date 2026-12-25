#include "fft/codelet.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <numeric>

namespace gw::fft {

namespace {
double cospi2(int p, int q) {  // cos(2 pi p/q), exact at multiples of 1/8 turn
  p %= q; if (p < 0) p += q;
  if (8 * p % q == 0) { static const double t[8] = {1, M_SQRT1_2, 0, -M_SQRT1_2, -1, -M_SQRT1_2, 0, M_SQRT1_2}; return t[8 * p / q]; }
  return double(cosl(2 * 3.14159265358979323846264338327950288L * p / q));
}
double sinpi2(int p, int q) { return cospi2(4 * p - q, 4 * q); }
}  // namespace

// ---------------------------------------------------------------- algebra

V Algebra::ratio(Sc a, Sc b) {
  double r = a.num / b.num;
  if (a.sym == b.sym) return std::fabs(r - 1) < 1e-15 ? V{} : d.constant(r);
  Slot s;
  s.num = r; s.a = a.sym; s.b = b.sym;
  return slot(s);
}
V Algebra::madd(V c, V x, Sc a, Sc b, double k) {
  a.num *= k;
  if (a.sym == b.sym && std::fabs(std::fabs(a.num / b.num) - 1) < 1e-15) return a.num / b.num > 0 ? d.add(c, x) : d.sub(c, x);
  bool neg = a.num < 0;
  if (neg) a.num = -a.num;
  if (b.num < 0) { b.num = -b.num; neg = !neg; }
  V m = ratio(a, b);
  return d.fma(c, neg ? -x : x, m);
}
Cx Algebra::rotate(Cx x, int p, int q) {
  p %= q; if (p < 0) p += q;
  // exp(-2 pi i p/q) = (-i)^m * exp(-2 pi i r/(4q)), |r| <= q/2
  int m = (8 * p + q) / (2 * q);                        // nearest quarter turn
  int r = 4 * p - m * q;                                // angle in units of 1/(4q) turn
  m &= 3;
  Cx y = x;
  if (r != 0) {
    double c = cospi2(r, 4 * q), t = sinpi2(r, 4 * q) / c;
    V tv = std::fabs(std::fabs(t) - 1) < 1e-15 ? V{} : d.constant(t);
    if (tv.id < 0) { y.re = t > 0 ? d.add(x.re, x.im) : d.sub(x.re, x.im); y.im = t > 0 ? d.sub(x.im, x.re) : d.add(x.im, x.re); }
    else { y.re = d.fma(x.re, x.im, tv); y.im = d.fma(x.im, -x.re, tv); }
    y.s.num *= c;
  }
  switch (m) {
    case 1: return {y.im, -y.re, y.s};
    case 2: return {-y.re, -y.im, y.s};
    case 3: return {-y.im, y.re, y.s};
    default: return y;
  }
}
Cx Algebra::twiddle(Cx x, int leg) {
  if (leg == 0) return x;
  Slot s;
  s.kind = SlotKind::Tan; s.a = leg;
  V t = slot(s);
  Cx y;
  y.re = d.fma(x.re, x.im, t);
  y.im = d.fma(x.im, -x.re, t);
  y.s = {x.s.num, leg};
  return y;
}

std::vector<Cx> Algebra::pow2(const std::vector<Cx>& x) {
  const int n = int(x.size());
  std::vector<Cx> X(x.size());
  auto bf = [&](Cx a, Cx b, Cx& p, Cx& q) {             // p, q = a +- b, scale of a
    p = {madd(a.re, b.re, b.s, a.s), madd(a.im, b.im, b.s, a.s), a.s};
    q = {madd(a.re, b.re, b.s, a.s, -1), madd(a.im, b.im, b.s, a.s, -1), a.s};
  };
  if (n == 2) { bf(x[0], x[1], X[0], X[1]); return X; }
  // Conjugate-pair split radix: odd legs in two quarter transforms with twiddles w^k and w^-k, whose cosines are equal and cancel.
  std::vector<Cx> e, o1, o3;
  for (int j = 0; j < n; j += 2) e.push_back(x[size_t(j)]);
  for (int j = 0; j < n / 4; j++) { o1.push_back(x[size_t(4 * j + 1)]); o3.push_back(x[size_t((4 * j - 1 + n) % n)]); }
  e = dft(e); o1 = dft(o1); o3 = dft(o3);
  for (int k = 0; k < n / 4; k++) {
    Cx a = rotate(o1[size_t(k)], k, n), b = rotate(o3[size_t(k)], -k, n), s, t;
    bf(a, b, s, t);
    t = {t.im, -t.re, t.s};                             // -i t
    bf(e[size_t(k)], s, X[size_t(k)], X[size_t(k + n / 2)]);
    bf(e[size_t(k + n / 4)], t, X[size_t(k + n / 4)], X[size_t(k + 3 * n / 4)]);
  }
  return X;
}

std::vector<Cx> Algebra::prime(const std::vector<Cx>& x) {
  const int p = int(x.size()), h = (p - 1) / 2;
  std::vector<Cx> X(x.size());
  std::vector<Cx> t(size_t(h) + 1), u(size_t(h) + 1);   // sums and differences of legs j and p-j
  for (int j = 1; j <= h; j++) {
    const Cx &a = x[size_t(j)], &b = x[size_t(p - j)];
    t[size_t(j)] = {madd(a.re, b.re, b.s, a.s), madd(a.im, b.im, b.s, a.s), a.s};
    u[size_t(j)] = {madd(a.re, b.re, b.s, a.s, -1), madd(a.im, b.im, b.s, a.s, -1), a.s};
  }
  const Cx& x0 = x[0];
  X[0] = x0;
  for (int j = 1; j <= h; j++) { X[0].re = madd(X[0].re, t[size_t(j)].re, t[size_t(j)].s, x0.s); X[0].im = madd(X[0].im, t[size_t(j)].im, t[size_t(j)].s, x0.s); }
  for (int k = 1; k <= h; k++) {
    Cx c = x0;
    for (int j = 1; j <= h; j++) {
      double w = cospi2(j * k, p);
      c.re = madd(c.re, t[size_t(j)].re, t[size_t(j)].s, x0.s, w); c.im = madd(c.im, t[size_t(j)].im, t[size_t(j)].s, x0.s, w);
    }
    double w1 = sinpi2(k, p);
    Cx s = u[1];
    s.s.num *= w1;
    for (int j = 2; j <= h; j++) {
      double w = sinpi2(j * k, p);
      s.re = madd(s.re, u[size_t(j)].re, u[size_t(j)].s, s.s, w); s.im = madd(s.im, u[size_t(j)].im, u[size_t(j)].s, s.s, w);
    }
    // X[k] = c - i s, X[p-k] = c + i s
    X[size_t(k)] = {madd(c.re, s.im, s.s, x0.s), madd(c.im, s.re, s.s, x0.s, -1), x0.s};
    X[size_t(p - k)] = {madd(c.re, s.im, s.s, x0.s, -1), madd(c.im, s.re, s.s, x0.s), x0.s};
  }
  return X;
}

std::vector<Cx> Algebra::dft(const std::vector<Cx>& x) {
  const int n = int(x.size());
  if (n == 1) return x;
  if ((n & (n - 1)) == 0) return pow2(x);
  // Largest power of the smallest prime; if n has a second prime, the two parts are coprime and need no twiddles (Good-Thomas).
  int p = 2;
  while (n % p) p++;
  int a = 1;
  while (n % (a * p) == 0) a *= p;
  std::vector<Cx> X(x.size());
  if (a < n) {
    const int b = n / a;
    std::vector<std::vector<Cx>> cols;
    for (int j2 = 0; j2 < b; j2++) {
      std::vector<Cx> c;
      for (int j1 = 0; j1 < a; j1++) c.push_back(x[size_t((b * j1 + a * j2) % n)]);
      cols.push_back(dft(c));
    }
    std::vector<std::vector<Cx>> rows;
    for (int k1 = 0; k1 < a; k1++) {
      std::vector<Cx> r;
      for (int j2 = 0; j2 < b; j2++) r.push_back(cols[size_t(j2)][size_t(k1)]);
      rows.push_back(dft(r));
    }
    for (int k = 0; k < n; k++) X[size_t(k)] = rows[size_t(k % a)][size_t(k % b)];
    return X;
  }
  if (a == p) return prime(x);
  const int m = n / p;                                  // Cooley-Tukey: p^e = m * p
  std::vector<std::vector<Cx>> cols;
  for (int j2 = 0; j2 < p; j2++) {
    std::vector<Cx> c;
    for (int j1 = 0; j1 < m; j1++) c.push_back(x[size_t(p * j1 + j2)]);
    cols.push_back(dft(c));
  }
  for (int k1 = 0; k1 < m; k1++) {
    std::vector<Cx> r;
    for (int j2 = 0; j2 < p; j2++) r.push_back(rotate(cols[size_t(j2)][size_t(k1)], j2 * k1, n));
    std::vector<Cx> y = dft(r);
    for (int k2 = 0; k2 < p; k2++) X[size_t(k1 + m * k2)] = y[size_t(k2)];
  }
  return X;
}

// ---------------------------------------------------------------- codelets and loops

// Lanes are held in the order in which vshufps / vunpcklpd deliver them from two interleaved vectors. vunpck of re and im restores the natural order, so no index
// vectors are needed.
int shuf_lane(int lanes, bool dbl, int p) {
  if (dbl) return p / 2 + (p & 1) * lanes / 2;
  return (p / 4) * 2 + (p & 1) + ((p >> 1) & 1) * lanes / 2;
}

namespace {

// Lanes over different transforms. 128 bits hold q consecutive real numbers of one transform; q vectors v[e], whose 128-bit lane l comes from transform l q + e, turn
// into q vectors of one number each with a q x q transposition inside the 128-bit lanes. The outer part of the transposition is done by loads with insertion
// and by extracting stores, which need no shuffle port (insertion: either of two ports).
void transpose4(Dag& d, V* v) {                         // its own inverse
  if (d.dbl) {
    const V a = d.shuf(Op::UnpckLo, v[0], v[1]), b = d.shuf(Op::UnpckHi, v[0], v[1]);
    v[0] = a; v[1] = b;
    return;
  }
  const V a = d.shuf(Op::UnpckLo, v[0], v[1]), b = d.shuf(Op::UnpckHi, v[0], v[1]), c = d.shuf(Op::UnpckLo, v[2], v[3]), e = d.shuf(Op::UnpckHi, v[2], v[3]);
  v[0] = d.shuf(Op::Unpck64Lo, a, c); v[1] = d.shuf(Op::Unpck64Hi, a, c); v[2] = d.shuf(Op::Unpck64Lo, b, e); v[3] = d.shuf(Op::Unpck64Hi, b, e);
}
std::vector<Cx> read_rows(Dag& d, const Pass& ps) {
  const int r = ps.radix, elt = d.dbl ? 8 : 4, q = 16 / elt, points = ps.in == In::RowsHalf ? r / 2 + 1 : r, numbers = ps.in == In::RowsReal ? points : 2 * points;
  std::vector<V> num(static_cast<size_t>(numbers));
  for (int c = 0; c < numbers; c += q) {
    const int at = std::min(c, numbers - q);            // the last group overlaps the one before it if need be
    V v[4];
    for (int e = 0; e < q; e++)
      for (int l = 0; l < d.lanes / q; l++) v[e] = d.insert128(v[e], int32_t((l * q + e) * ps.in_stride + at * elt), l);
    transpose4(d, v);
    for (int e = 0; e < q; e++) if (at + e >= c) num[size_t(at + e)] = v[e];
  }
  std::vector<Cx> x(static_cast<size_t>(r));
  for (int i = 0; i < points; i++) {
    Cx& y = x[size_t(i)];
    if (ps.in == In::RowsReal) { y.re = num[size_t(i)]; continue; }
    y.re = num[size_t(2 * i)]; y.im = num[size_t(2 * i + 1)];
    if (ps.swap_in) std::swap(y.re, y.im);
    if (ps.in == In::RowsHalf) {                        // x real = DFT(conj X), and conj X[r - i] = X[i]
      if (i == 0 || 2 * i == r) { y.im = {}; continue; }
      x[size_t(r - i)] = y;
      y.im = -y.im;
    }
  }
  return x;
}
void write_rows(Dag& d, const Pass& ps, const std::vector<Cx>& X) {
  const int elt = d.dbl ? 8 : 4, q = 16 / elt, points = ps.out == Out::RowsHalf ? ps.radix / 2 + 1 : ps.radix, numbers = ps.out == Out::RowsReal ? points : 2 * points;
  for (int c = 0; c < numbers; c += q) {
    const int at = std::min(c, numbers - q);
    V v[4];
    for (int e = 0; e < q; e++) v[e] = ps.out == Out::RowsReal ? X[size_t(at + e)].re : (at + e) % 2 ? X[size_t((at + e) / 2)].im : X[size_t((at + e) / 2)].re;
    for (int e = 0; e < q; e++) v[e] = d.pos(v[e]);
    transpose4(d, v);
    for (int e = 0; e < q; e++)
      for (int l = 0; l < d.lanes / q; l++) d.store(Op::StoreLane128, v[e], int32_t((l * q + e) * ps.out_stride + at * elt), l);
  }
}

// ---- whole transforms in registers
//
// n = r1 r2 points, x[r2 j + c] -> X[k + r1 z]: transforms of length r1 over j, twiddle factors w^(c k), transforms of length r2 over c. Every number is described
// by the bits of its coordinates (which transform t, c, k, z, real or imaginary part). Each bit is either a bit of the vector's number or a position in the lane
// number; a step of a transposition exchanges one of each with a single two-operand shuffle per vector. Inputs and outputs are whole vectors of consecutive
// points, so memory is touched in order.
enum { kT = 0, kC = 8, kK = 16, kZ = 24, kRi = 32 };    // kind of coordinate, plus the number of the bit
struct Point { int t = 0, c = 0, k = 0, z = 0, ri = 0; };
struct Grid {
  std::vector<int> vec, lane;                           // which bit is where, least significant first
  std::vector<V> v;
  Grid(std::vector<int> vec_, std::vector<int> lane_) : vec(std::move(vec_)), lane(std::move(lane_)), v(size_t(1) << vec.size()) {}
  static int bit(int label, const Point& p) { const int x[5] = {p.t, p.c, p.k, p.z, p.ri}; return x[label / 8] >> (label % 8) & 1; }
  V& at(const Point& p) { size_t i = 0; for (size_t b = 0; b < vec.size(); b++) i |= size_t(bit(vec[b], p)) << b; return v[i]; }
  // The part of coordinate `kind` that varies over the lanes, for lane l.
  int in_lane(int kind, int l) const { int x = 0; for (size_t p = 0; p < lane.size(); p++) if (lane[p] / 8 == kind / 8) x |= (l >> p & 1) << (lane[p] % 8); return x; }
  // Bit `out` leaves the lanes, bit `in` enters. keep (fp32, positions 0 and 1): `in` takes exactly the place of `out`; otherwise the cheapest shuffle decides.
  void swap(Dag& d, int out, int in, bool keep = false) {
    const size_t p = size_t(std::find(lane.begin(), lane.end(), out) - lane.begin()), q = size_t(std::find(vec.begin(), vec.end(), in) - vec.begin());
    if (p == lane.size() || q == vec.size()) abort();
    const size_t in128 = d.dbl ? 1 : 2;                 // positions inside 128 bits
    std::vector<int64_t> i0, i1;
    if (!d.dbl && p == 0 && keep) for (int l = 0; l < d.lanes; l++) { i0.push_back(l & 1 ? d.lanes + l - 1 : l); i1.push_back(l & 1 ? d.lanes + l : l + 1); }
    for (size_t i = 0; i < v.size(); i++) {
      if (i >> q & 1) continue;
      V &a = v[i], &b = v[i | size_t(1) << q], lo, hi;
      if (p >= in128) { const bool top = p + 1 == lane.size(); lo = d.shuf(Op::Shuf128, a, b, top ? 0x44 : 0x88); hi = d.shuf(Op::Shuf128, a, b, top ? 0xEE : 0xDD); }
      else if (d.dbl || (p == 1 && !keep)) { lo = d.shuf(Op::UnpckLo, a, b); hi = d.shuf(Op::UnpckHi, a, b); }
      else if (p == 1) { lo = d.shuf(Op::Unpck64Lo, a, b); hi = d.shuf(Op::Unpck64Hi, a, b); }
      else if (keep) { lo = d.perm2(a, b, d.indexvec(i0)); hi = d.perm2(a, b, d.indexvec(i1)); }
      else { lo = d.shuf(Op::ShufP, a, b, 0x88); hi = d.shuf(Op::ShufP, a, b, 0xDD); }
      a = lo; b = hi;
    }
    vec[q] = out;
    if (p >= in128) { for (size_t s = p; s + 1 < lane.size(); s++) lane[s] = lane[s + 1]; lane.back() = in; }
    else if (d.dbl || keep) lane[p] = in;
    else if (p == 1) { lane[1] = lane[0]; lane[0] = in; }
    else { lane[0] = lane[1]; lane[1] = in; }
  }
};
int log2i(int x) { int l = 0; while (1 << l < x) l++; return l; }

void build_short(Dag& d, const Pass& ps) {
  const int r1 = ps.radix, r2 = ps.radix2, G = short_group(d.dbl, d.lanes, r1, r2), W = d.lanes, cx = d.dbl ? 16 : 8, per = W / 2, low = log2i(per);
  const int lr1 = log2i(r1), lr2 = log2i(r2), copies = ps.in_stride || ps.out_stride ? G : 1;
  Algebra al(d);
  // Which bit fills the lanes that become free when real and imaginary parts are separated: a further bit of c or of k, or else the number of the transform.
  const int e1 = r2 >= W ? kC + low : kT, e2 = r1 >= W ? kK + low : kT;
  std::vector<int> outside;                             // vector bits that do not take part in the first butterfly
  if (G == 2) outside.push_back(kT);
  for (int b = low; b < lr2; b++) outside.push_back(kC + b);
  auto without = [](std::vector<int> v, int x) { v.erase(std::find(v.begin(), v.end(), x)); return v; };
  std::vector<int> from{kRi};
  for (int b = 0; b < low; b++) from.push_back(kC + b);

  std::vector<Grid> in;                                 // per leg j
  for (int j = 0; j < r1; j++) {
    Grid g(outside, from);
    for (int t = 0; t < G; t++)
      for (int c = 0; c < r2; c += per) { Point p; p.t = t; p.c = c; g.at(p) = d.load(int32_t((copies > 1 ? t : 0) * ps.in_stride + (int64_t(j) * r2 + c) * cx)); }
    g.swap(d, kRi, e1);
    in.push_back(std::move(g));
  }
  std::vector<int> rest = without(outside, e1), mid = rest;
  mid.push_back(kRi);
  for (int b = 0; b < lr1; b++) mid.push_back(kK + b);
  // Visits every combination of the given bits.
  auto each = [](const std::vector<int>& bits, auto f) {
    for (int i = 0; i < 1 << bits.size(); i++) {
      Point p;
      int* x[4] = {&p.t, &p.c, &p.k, &p.z};
      for (size_t b = 0; b < bits.size(); b++) *x[bits[b] / 8] |= (i >> b & 1) << (bits[b] % 8);
      f(p);
    }
  };
  Grid m(mid, in[0].lane);
  each(rest, [&](Point p) {
    std::vector<Cx> x;
    for (Grid& g : in) { Cx c; p.ri = 0; c.re = g.at(p); p.ri = 1; c.im = g.at(p); if (ps.swap_in) std::swap(c.re, c.im); x.push_back(c); }
    const std::vector<Cx> X = al.dft(x);
    for (int k = 0; k < r1; k++) { p.k = k; p.ri = 0; m.at(p) = d.pos(X[size_t(k)].re); p.ri = 1; m.at(p) = d.pos(X[size_t(k)].im); }
  });

  // Lanes c -> lanes k, ending in the order that the last step (merging real and imaginary parts) needs: e2 where that step takes a bit out, k ascending elsewhere.
  if (d.dbl) {
    if (e1 != e2) m.swap(d, e1, e2);
    m.swap(d, kC, kK); m.swap(d, kC + 1, kK + 1);
  } else {
    if (e1 == e2) m.swap(d, kC, kK, true);
    else { m.swap(d, e1, kK); m.swap(d, kC, e2, true); }
    m.swap(d, kC + 1, kK + 1); m.swap(d, kC + 2, kK + 2);
  }

  std::vector<int> rest2;
  for (int b : m.vec) if (b / 8 != kC / 8 && b != kRi) rest2.push_back(b);
  std::vector<int> last = rest2;
  last.push_back(kRi);
  for (int b = 0; b < lr2; b++) last.push_back(kZ + b);
  Grid o(last, m.lane);
  each(rest2, [&](Point p) {
    al.slot = [&, p](const Slot& s) {
      const long double tiny = d.dbl ? 0x1p-70L : 0x1p-34L;  // instead of a cosine of zero, as in the tables
      std::vector<double> v;
      for (int l = 0; l < W; l++) {
        const long double w = 2 * 3.14159265358979323846264338327950288L * (p.k | m.in_lane(kK, l)) / (long double)(r1 * r2);
        auto c = [&](int j) { const long double x = j < 0 ? 1 : cosl(w * j); return fabsl(x) < tiny ? (x < 0 ? -tiny : tiny) : x; };
        v.push_back(double(s.kind == SlotKind::Tan ? sinl(w * s.a) / c(s.a) : s.num * c(s.a) / c(s.b)));
      }
      return d.constvec(v);
    };
    std::vector<Cx> x;
    for (int c = 0; c < r2; c++) { Cx y; p.c = c; p.ri = 0; y.re = m.at(p); p.ri = 1; y.im = m.at(p); x.push_back(al.twiddle(y, c)); }
    std::vector<Cx> X = al.dft(x);
    for (int z = 0; z < r2; z++) {
      Cx& y = X[size_t(z)];
      if (ps.swap_out) std::swap(y.re, y.im);
      p.z = z; p.ri = 0; o.at(p) = d.pos(y.re); p.ri = 1; o.at(p) = d.pos(y.im);
    }
  });
  o.swap(d, e2, kRi);
  for (int t = 0; t < copies; t++)
    for (int z = 0; z < r2; z++)
      for (int k = 0; k < r1; k += per) { Point p; p.t = t; p.k = k; p.z = z; d.store(ps.nt ? Op::StoreNt : Op::Store, o.at(p), int32_t(t * ps.out_stride + (int64_t(z) * r1 + k) * cx)); }
}

void build_codelet(Dag& d, const Pass& ps, int lanes) {
  if (ps.radix2) return build_short(d, ps);
  Algebra al(d);
  if (ps.tw == Tw::Mixed)                               // the part of the angle that depends on the lane
    al.slot = [&d, &ps, lanes](const Slot& s) {
      std::vector<double> v;
      for (int l = 0; l < lanes; l++) {
        const long double w = 2 * 3.14159265358979323846264338327950288L * shuf_lane(lanes, d.dbl, l) / (long double)ps.tw_n;
        auto c = [&](int j) { long double x = j < 0 ? 1 : cosl(w * j); return fabsl(x) < 1e-18L ? 1e-18L : x; };
        v.push_back(double(s.kind == SlotKind::Tan ? sinl(w * s.a) / c(s.a) : s.num * c(s.a) / c(s.b)));
      }
      return d.constvec(v);
    };
  const int elt = d.dbl ? 8 : 4, vb = lanes * elt, r = ps.radix;
  std::vector<Cx> x;
  if (ps.in >= In::Rows) x = read_rows(d, ps);
  else for (int i = 0; i < r; i++) {
    const int32_t at = int32_t(i * ps.in_stride);
    Cx c;
    if (ps.in == In::Split) { c.re = d.load(at); c.im = d.load(at + vb); }
    else {
      V a = d.load(at, ps.in_lanes ? 3 : 0), b = d.load(at + vb, ps.in_lanes ? 4 : 0);
      if (d.dbl) { c.re = d.shuf(Op::UnpckLo, a, b); c.im = d.shuf(Op::UnpckHi, a, b); }
      else { c.re = d.shuf(Op::ShufP, a, b, 0x88); c.im = d.shuf(Op::ShufP, a, b, 0xDD); }
    }
    if (ps.swap_in) std::swap(c.re, c.im);
    if (ps.tw == Tw::Mixed && i) {                      // the part that depends on the block
      Slot sc, ss;
      sc.kind = SlotKind::Cos; ss.kind = SlotKind::Sin; sc.a = ss.a = i;
      V wc = d.slot(sc), ws = d.slot(ss), re = d.fma(d.mul(c.re, wc), c.im, ws);
      c.im = d.fma(d.mul(c.im, wc), -c.re, ws);
      c.re = re;
    }
    if (ps.tw != Tw::None) c = al.twiddle(c, i);
    x.push_back(c);
  }
  std::vector<Cx> X = ps.identity ? x : al.dft(x);
  if (ps.swap_out) for (Cx& c : X) std::swap(c.re, c.im);
  if (ps.out < Out::Rows) for (Cx& c : X) { c.re = d.pos(c.re); c.im = d.pos(c.im); }  // cheaper before a shuffle than after it

  const Op st = ps.nt ? Op::StoreNt : Op::Store;
  switch (ps.out) {
    case Out::Rows: case Out::RowsReal: case Out::RowsHalf: write_rows(d, ps, X); break;
    case Out::Split:
      for (int k = 0; k < r; k++) { int32_t at = int32_t(k * ps.out_stride); d.store(st, X[size_t(k)].re, at); d.store(st, X[size_t(k)].im, at + vb); }
      break;
    case Out::Interleaved: {
      const int m1 = ps.out_lanes ? 1 : 0, m2 = ps.out_lanes ? 2 : 0;
      for (int k = 0; k < r; k++) {
        int32_t at = int32_t(k * ps.out_stride);
        d.store(st, d.shuf(Op::UnpckLo, X[size_t(k)].re, X[size_t(k)].im), at, m1);
        d.store(st, d.shuf(Op::UnpckHi, X[size_t(k)].re, X[size_t(k)].im), at + vb, m2);
      }
      break;
    }
    case Out::SplitTransposed: {
      // Row j (= lane) receives X[0..r) of its column in blocks of `lanes` elements, re then im, in shuf_lane order, zero-padded. Quarter vectors are written with
      // vextractf32x4, which needs no shuffle port: the last two of the four transposition stages are free.
      const int64_t block = ps.out_block ? ps.out_block : 2 * vb;
      const int blocks = (r + lanes - 1) / lanes, per = 16 / elt;                              // per = elements in 128 bits
      auto leg = [&](int block, int p) { int k = block * lanes + shuf_lane(lanes, d.dbl, p); return k < r ? X[size_t(k)] : Cx{}; };
      for (int bl = 0; bl < blocks; bl++)
        for (int q = 0; q < lanes / per; q++)
          for (int part = 0; part < 2; part++) {
            V v[4], w[4];
            for (int e = 0; e < per; e++) { Cx c = leg(bl, q * per + e); v[e] = part ? c.im : c.re; }
            if (d.dbl) { w[0] = d.shuf(Op::UnpckLo, v[0], v[1]); w[1] = d.shuf(Op::UnpckHi, v[0], v[1]); }
            else {
              V a = d.shuf(Op::UnpckLo, v[0], v[1]), b = d.shuf(Op::UnpckHi, v[0], v[1]), c = d.shuf(Op::UnpckLo, v[2], v[3]), e = d.shuf(Op::UnpckHi, v[2], v[3]);
              w[0] = d.shuf(Op::Unpck64Lo, a, c); w[1] = d.shuf(Op::Unpck64Hi, a, c); w[2] = d.shuf(Op::Unpck64Lo, b, e); w[3] = d.shuf(Op::Unpck64Hi, b, e);
            }
            for (int e = 0; e < per; e++)
              for (int l = 0; l < lanes / per; l++) {
                int row = shuf_lane(lanes, d.dbl, l * per + e);
                d.store(Op::StoreLane128, w[e], int32_t(row * ps.out_stride + bl * block + part * vb + q * 16), l);
              }
          }
      break;
    }
  }
}

}  // namespace

int short_group(bool dbl, int lanes, int r1, int r2) {
  const int per = lanes / 2;
  if ((r1 & (r1 - 1)) || (r2 & (r2 - 1)) || r1 < per || r2 < per) return 0;
  return r1 >= lanes && r2 >= lanes ? 1 : 2;
}

int64_t real_blocks(int64_t h, int lanes) { return (h + 1 + 2 * lanes - 1) / (2 * lanes); }

PassCode emit_real_pass(bool dbl, int lanes, bool c2r, int64_t h) {
  const int elt = dbl ? 8 : 4, vb = lanes * elt, half = lanes / 2;
  Asm as(dbl, vb);
  // rdi, r11: input, ascending and descending; rsi, r9: output likewise; rdx twiddles; rcx constants; r8 count. rbx, r10, rax: scratch. The seventh argument, on
  // the stack, says whether the last iteration is the one in the middle.
  as.push(RBX); as.push(RBP);
  as.mov(RBP, RSP);
  as.mov(RAX, Mem{RBP, 24});
  const size_t frame_at = as.here() + 3;
  as.code.insert(as.code.end(), {0x48, 0x81, 0xEC, 0, 0, 0, 0});
  as.and_(RSP, -64);
  as.mov(R11, RDI); as.add(R11, R9);
  as.add(R9, RSI);

  // Elements left for the last block: [K, h - K], K = lanes * (blocks - 1).
  const int64_t K = lanes * (real_blocks(h, lanes) - 1), left = h - 2 * K + 1, take = left < lanes ? left : lanes;
  const uint64_t lo = (1ull << (2 * take)) - 1, all = (1ull << (2 * lanes)) - 1, hi = all & ~(all >> (2 * take));
  as.align(64);
  const size_t top = as.here();
  for (int part = 0; part < 2; part++) {                // k1, k2: ascending block; k3, k4: descending block
    as.mov_imm(R10, int64_t(all));
    as.mov_imm(RBX, int64_t(part ? hi : lo));
    as.cmp(R8, RAX);
    as.cmov_eq(R10, RBX);
    as.kmov(1 + 2 * part, R10);
    as.shr(R10, lanes);
    as.kmov(2 + 2 * part, R10);
  }

  Dag d(dbl, lanes);
  Algebra al(d);
  V a0 = d.load(0), a1 = d.load(vb), b0 = d.load(0, 0, 1), b1 = d.load(vb, 0, 1);
  Cx a, b;                                              // element k and conj(element h-k), lanes in shuf_lane order
  if (dbl) { a.re = d.shuf(Op::UnpckLo, a0, a1); a.im = d.shuf(Op::UnpckHi, a0, a1); }
  else { a.re = d.shuf(Op::ShufP, a0, a1, 0x88); a.im = d.shuf(Op::ShufP, a0, a1, 0xDD); }
  std::vector<int64_t> ire, iim, irl, irh;
  for (int p = 0; p < lanes; p++) { int e = lanes - 1 - shuf_lane(lanes, dbl, p); ire.push_back(2 * e); iim.push_back(2 * e + 1); }
  std::vector<int> at(static_cast<size_t>(lanes));
  for (int p = 0; p < lanes; p++) at[size_t(lanes - 1 - shuf_lane(lanes, dbl, p))] = p;
  for (int e = 0; e < half; e++) {
    irl.push_back(at[size_t(e)]); irl.push_back(lanes + at[size_t(e)]);
    irh.push_back(at[size_t(e + half)]); irh.push_back(lanes + at[size_t(e + half)]);
  }
  b.re = d.perm2(b0, b1, d.indexvec(ire));
  b.im = -d.perm2(b0, b1, d.indexvec(iim));
  V sr = d.add(a.re, b.re), si = d.add(a.im, b.im), dr = d.sub(a.re, b.re), di = d.sub(a.im, b.im);
  Cx o;
  Slot t, c;
  t.kind = SlotKind::Tan; t.a = 1;
  c.a = 1; c.num = c2r ? 1 : 0.5;
  V tv = d.slot(t), cv = d.slot(c);
  if (!c2r) {                                           // X = (S - i w D) / 2, w = c (1 - i t)
    o.re = d.fma(di, -dr, tv); o.im = d.fma(-dr, -di, tv);
    sr = d.mul(sr, d.constant(0.5)); si = d.mul(si, d.constant(0.5));
  } else {                                              // Z = S + i conj(w) D
    o.re = d.fma(-di, -dr, tv); o.im = d.fma(dr, -di, tv);
  }
  V ur = d.fma(sr, o.re, cv), ui = d.fma(si, o.im, cv), vr = d.fma(sr, -o.re, cv), vi = d.fma(-si, o.im, cv);
  d.store(Op::Store, d.shuf(Op::UnpckLo, ur, ui), 0, 1);
  d.store(Op::Store, d.shuf(Op::UnpckHi, ur, ui), vb, 2);
  d.store(Op::Store, d.perm2(vr, vi, d.indexvec(irl)), 0, 3, 1);
  d.store(Op::Store, d.perm2(vr, vi, d.indexvec(irh)), vb, 4, 1);
  Dag::Bases bs{{RDI, R11}, {RSI, R9}, RDX, RCX, RSP};
  PassCode out;
  int frame = 0;
  out.stats = d.emit(as, bs, true, out.pool, &frame);
  out.slots = d.slots;
  as.add(RDI, 2 * vb); as.add(RSI, 2 * vb); as.add(R11, -2 * vb); as.add(R9, -2 * vb);
  as.add(RDX, int64_t(out.slots.size()) * vb);
  as.add(R8, -1);
  as.jnz(top);
  as.mov(RSP, RBP);
  as.pop(RBP); as.pop(RBX);
  as.vzeroupper();
  as.ret();
  frame = (frame + 127) & ~63;
  memcpy(&as.code[frame_at], &frame, 4);
  out.code = std::move(as.code);
  return out;
}

PassCode emit_pass(bool dbl, int lanes, const Pass& ps) {
  const int elt = dbl ? 8 : 4, vb = lanes * elt;
  Asm as(dbl, vb);
  // Arguments: rdi in, rsi out, rdx tw (all three move), rcx constants, r8 count of the outermost loop, r9 tail flag. Inner loop counters: rax, r10.
  // rbp: caller's stack pointer. r11, rbx: scratch.
  const int nl = int(ps.loops.size());
  if (nl < 1 || nl > 3) abort();
  Gpr cnt[3] = {RAX, R10, R10};
  cnt[nl - 1] = R8;
  as.push(RBX); as.push(RBP);
  as.mov(RBP, RSP);
  const size_t frame_at = as.here() + 3;                // sub rsp, imm32: patched below
  as.code.insert(as.code.end(), {0x48, 0x81, 0xEC, 0, 0, 0, 0});
  as.and_(RSP, -64);

  Dag d(dbl, lanes);
  build_codelet(d, ps, lanes);
  // Displacements up to +-8 KB fit into one byte: centre the pointers.
  const int64_t short_bytes = ps.radix2 ? 2 * int64_t(ps.radix * ps.radix2) * elt : 0;
  const int64_t span_in = ps.radix2 ? ps.in_stride + short_bytes : ((ps.in >= In::Rows ? lanes : ps.radix) - 1) * ps.in_stride, span_out = ps.radix2 ? ps.out_stride + short_bytes : (ps.out >= Out::Rows ? (lanes - 1) * ps.out_stride : ps.out == Out::SplitTransposed ? (lanes - 1) * ps.out_stride + (ps.radix / lanes) * ps.out_block : (ps.radix - 1) * ps.out_stride);
  Dag::Bases b{{RDI, RDI}, {RSI, RSI}, RDX, RCX, RSP};
  b.in_bias = span_in >= 128 * vb ? 128 * vb : 0;
  b.out_bias = span_out >= 128 * vb ? 128 * vb : 0;
  b.tw_bias = ps.tw == Tw::None ? 0 : ps.tw == Tw::Vector ? 128 * vb : 128 * elt;
  b.tw_bcast = ps.tw != Tw::Vector;
  as.add(RDI, b.in_bias); as.add(RSI, b.out_bias); as.add(RDX, b.tw_bias);

  const uint64_t all = (1ull << (2 * lanes)) - 1;
  if (ps.in_lanes) {                                    // k3, k4: the elements that exist in the two interleaved vectors of a leg
    const uint64_t m = (1ull << (2 * ps.in_lanes)) - 1;
    as.mov_imm(R11, int64_t(m)); as.kmov(3, R11);
    as.mov_imm(R11, int64_t(m >> lanes)); as.kmov(4, R11);
  }
  if (ps.out_lanes && !ps.out_lanes_last_only) {        // k1, k2: likewise for stores
    const uint64_t m = (1ull << (2 * ps.out_lanes)) - 1;
    as.mov_imm(R11, int64_t(m)); as.kmov(1, R11);
    as.mov_imm(R11, int64_t(m >> lanes)); as.kmov(2, R11);
  }
  size_t top[3] = {};
  for (int l = nl - 1; l >= 0; l--) {
    if (l < nl - 1) as.mov_imm(cnt[l], ps.loops[size_t(l)].count);
    if (l == 0) as.align(64);
    top[l] = as.here();
  }
  if (ps.out_lanes && ps.out_lanes_last_only) {
    as.mov_imm(R11, int64_t(all));
    as.mov_imm(RBX, int64_t((1ull << (2 * ps.out_lanes)) - 1));
    as.cmp(cnt[0], R9);
    as.cmov_eq(R11, RBX);
    as.kmov(1, R11);
    as.shr(R11, lanes);
    as.kmov(2, R11);
  }
  PassCode out;
  int frame = 0;
  // The lines the codelet will touch prefetch_in / prefetch_out bytes further on.
  std::vector<Dag::Prefetch> lines;
  auto ahead = [&](Gpr base, int64_t bias, int64_t distance, int64_t parts, int64_t stride, int64_t bytes, int hint) {
    for (int64_t i = 0; i < parts; i++)
      for (int64_t k = 0; k < bytes; k += 64) lines.push_back({Mem{base, int32_t(i * stride + distance + k - bias)}, hint});
  };
  const int cx = 2 * elt, half = ps.radix / 2 + 1;
  if (ps.prefetch_in) {
    if (ps.radix2) ahead(RDI, b.in_bias, ps.prefetch_in, short_group(dbl, lanes, ps.radix, ps.radix2), ps.in_stride, short_bytes, ps.prefetch_hint);
    else if (ps.in >= In::Rows) ahead(RDI, b.in_bias, ps.prefetch_in, lanes, ps.in_stride, ps.in == In::Rows ? ps.radix * cx : ps.in == In::RowsReal ? ps.radix * elt : half * cx, ps.prefetch_hint);
    else ahead(RDI, b.in_bias, ps.prefetch_in, ps.radix, ps.in_stride, 2 * vb, ps.prefetch_hint);
  }
  if (ps.prefetch_out) {
    if (ps.radix2) ahead(RSI, b.out_bias, ps.prefetch_out, short_group(dbl, lanes, ps.radix, ps.radix2), ps.out_stride, short_bytes, 0);
    else if (ps.out >= Out::Rows) ahead(RSI, b.out_bias, ps.prefetch_out, lanes, ps.out_stride, ps.out == Out::Rows ? ps.radix * cx : ps.out == Out::RowsReal ? ps.radix * elt : half * cx, 0);
    else if (ps.out == Out::SplitTransposed) ahead(RSI, b.out_bias, ps.prefetch_out, lanes, ps.out_stride, (ps.radix + lanes - 1) / lanes * 2 * vb, 0);
    else ahead(RSI, b.out_bias, ps.prefetch_out, ps.radix, ps.out_stride, 2 * vb, 0);
  }
  // Interleave the two lists.
  if (ps.prefetch_in && ps.prefetch_out) {
    std::vector<Dag::Prefetch> mixed;
    const size_t in_lines = size_t(std::find_if(lines.begin(), lines.end(), [](const Dag::Prefetch& p) { return p.at.base == RSI; }) - lines.begin()), out_lines = lines.size() - in_lines;
    for (size_t i = 0, o = 0; i < in_lines || o < out_lines;)
      if (o * in_lines <= i * out_lines && o < out_lines) mixed.push_back(lines[in_lines + o++]); else if (i < in_lines) mixed.push_back(lines[i++]); else mixed.push_back(lines[in_lines + o++]);
    lines = mixed;
  }
  out.stats = d.emit(as, b, ps.in_place, out.pool, &frame, lines);
  out.slots = d.slots;
  const int64_t row_bytes = int64_t(out.slots.size()) * (b.tw_bcast ? elt : vb);
  for (int l = 0; l < nl; l++) {
    const Loop& L = ps.loops[size_t(l)];
    as.add(RDI, L.in_step);
    as.add(RSI, L.out_step);
    as.add(RDX, L.tw_rows * row_bytes);
    as.add(cnt[l], -1);
    as.jnz(top[l]);
  }
  as.mov(RSP, RBP);
  as.pop(RBP); as.pop(RBX);
  as.vzeroupper();
  as.ret();
  frame = (frame + 63 + 64) & ~63;
  memcpy(&as.code[frame_at], &frame, 4);
  out.code = std::move(as.code);
  return out;
}

std::vector<uint8_t> emit_product(bool dbl) {
  // rdi x, rsi y, rdx w, rcx count. zmm0-3: x, zmm4-7: x with re and im exchanged, times im(w). One shuffle, one multiplication, one fmaddsub per vector.
  Asm as(dbl, 64);
  as.align(64);
  const size_t top = as.here();
  for (int i = 0; i < 4; i++) as.load(i, Mem{RDI, i * 64});
  for (int i = 0; i < 4; i++) as.perm_in128(4 + i, i, dbl ? 0x55 : 0xB1);
  for (int i = 0; i < 4; i++) as.op(kMul, 4 + i, 4 + i, Mem{RDX, i * 128 + 64});
  for (int i = 0; i < 4; i++) as.fma(kFmaddsub, k132, i, 4 + i, Mem{RDX, i * 128});  // x re(w) -+ exchanged x im(w)
  for (int i = 0; i < 4; i++) as.store(Mem{RSI, i * 64}, i);
  as.add(RDI, 256); as.add(RSI, 256); as.add(RDX, 512);
  as.add(RCX, -1);
  as.jnz(top);
  as.vzeroupper();
  as.ret();
  return as.code;
}

std::shared_ptr<const PassCode> cached_pass(bool dbl, int lanes, const Pass& p) {
  std::vector<int64_t> key{dbl, lanes, p.radix, p.radix2, int64_t(p.in), int64_t(p.out), int64_t(p.tw), p.tw_n, p.in_stride, p.out_stride, p.out_block, p.swap_in, p.swap_out, p.in_lanes, p.out_lanes,
                           p.out_lanes_last_only, p.in_place, p.nt, p.identity, p.prefetch_in, p.prefetch_out, p.prefetch_hint};
  for (size_t i = 0; i < p.loops.size(); i++) {         // the outermost count is an argument
    const Loop& l = p.loops[i];
    key.insert(key.end(), {i + 1 < p.loops.size() ? l.count : 0, l.in_step, l.out_step, l.tw_rows});
  }
  static std::mutex mu;
  static auto* cache = new std::map<std::vector<int64_t>, std::shared_ptr<const PassCode>>;
  static size_t bytes = 0;
  {
    std::lock_guard g(mu);
    auto it = cache->find(key);
    if (it != cache->end()) return it->second;
  }
  auto code = std::make_shared<const PassCode>(emit_pass(dbl, lanes, p));
  std::lock_guard g(mu);
  if (bytes > (16u << 20)) { cache->clear(); bytes = 0; }
  bytes += code->code.size() + code->pool.size();
  cache->emplace(std::move(key), code);
  return code;
}

}  // namespace gw::fft
