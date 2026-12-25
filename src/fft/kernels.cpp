#include "fft/kernels.h"

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace gw::fft {

int vector_lanes(bool dbl) { return dbl ? 8 : 16; }

// ---------------------------------------------------------------- memory

Blob::~Blob() {
  if (code_map_) munmap(code_map_, code_bytes_);
  if (data_map_) munmap(data_map_, data_bytes_);
}
size_t Blob::add_code(const std::vector<uint8_t>& c) {
  while (code_.size() % 64) code_.push_back(0xCC);
  size_t at = code_.size();
  code_.insert(code_.end(), c.begin(), c.end());
  return at;
}
std::vector<uint8_t>& Blob::table(size_t* at) {
  tables_.resize((tables_.size() + 63) & ~size_t(63));
  *at = tables_.size();
  return tables_;
}
bool Blob::commit() {
  const size_t huge = 2 << 20;
  auto map = [&](size_t bytes) -> uint8_t* {
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (bytes >= huge) madvise(p, bytes, MADV_HUGEPAGE);
    return static_cast<uint8_t*>(p);
  };
  code_bytes_ = (code_.size() + 4096) & ~size_t(4095);
  data_bytes_ = (tables_.size() + 4096) & ~size_t(4095);
  if (!(code_map_ = map(code_bytes_)) || !(data_map_ = map(data_bytes_))) return false;
  if (!code_.empty()) memcpy(code_map_, code_.data(), code_.size());
  if (!tables_.empty()) memcpy(data_map_, tables_.data(), tables_.size());
  std::vector<uint8_t>().swap(code_);
  std::vector<uint8_t>().swap(tables_);
  return mprotect(code_map_, code_bytes_, PROT_READ | PROT_EXEC) == 0;
}
void Kern::resolve(const Blob& b) {
  fn = reinterpret_cast<PassFn>(reinterpret_cast<uintptr_t>(b.code_at(code_off)));
  tw = b.table_at(tw_off);
  cst = b.table_at(cst_off);
}

// ---------------------------------------------------------------- twiddles

Roots::Roots(int64_t n) : n_(n), step_(1) {
  while (step_ * step_ < n) step_ *= 2;
  auto fill = [&](std::vector<long double>& v, int64_t count, int64_t mul) {
    for (int64_t i = 0; i < count; i++) {
      long double a = 2 * 3.14159265358979323846264338327950288L * (long double)(i * mul) / (long double)n;
      v.push_back(cosl(a)); v.push_back(sinl(a));
    }
  };
  fill(lo_, step_, 1);
  fill(hi_, n / step_ + 1, step_);
}
void Roots::get(int64_t m, long double* c, long double* s) const {
  m %= n_; if (m < 0) m += n_;
  // Reduce to the first octant, where both tables are most accurate and symmetric values come out identical.
  int64_t q = 0;
  int64_t r = 8 * m;
  bool swap = false, nc = false, ns = false;
  if (r > 4 * n_) { m = n_ - m; r = 8 * m; ns = true; }
  if (r > 2 * n_) { q = 1; }
  // m in [0, n/2]; angles above a quarter turn: cos(pi - x) = -cos x
  long double cc, ss;
  auto at = [&](int64_t k, long double* a, long double* b) {
    const long double *h = &hi_[size_t(2 * (k / step_))], *l = &lo_[size_t(2 * (k % step_))];
    *a = h[0] * l[0] - h[1] * l[1];
    *b = h[0] * l[1] + h[1] * l[0];
  };
  if (q && n_ % 2 == 0) { m = n_ / 2 - m; nc = true; r = 8 * m; }
  if (r > n_ && n_ % 4 == 0) { m = n_ / 4 - m; swap = true; }
  if (m >= 0) at(m, &cc, &ss); else { at(-m, &cc, &ss); ss = -ss; }
  if (m == 0) { cc = 1; ss = 0; }
  if (swap) std::swap(cc, ss);
  *c = nc ? -cc : cc;
  *s = ns ? -ss : ss;
}

namespace {

double butterfly_cost(int r, bool tw);

// Appends one row of table: every slot for every lane, with theta_j = 2 pi j k(lane) / n.
template <class F> void append_slots(std::vector<uint8_t>& t, const std::vector<Slot>& slots, const Roots& rt, int64_t n, bool dbl, int lanes, F k) {
  // A cosine of zero would make ratios infinite. Its replacement must be far below the rounding error of w and far above the underflow threshold.
  const long double tiny = dbl ? 0x1p-70L : 0x1p-34L;
  auto cosine = [&](int j, int l) {
    if (j < 0) return 1.0L;
    long double c, s;
    rt.get(int64_t(__int128(j) * k(l) % n), &c, &s);
    return fabsl(c) < tiny ? (c < 0 ? -tiny : tiny) : c;
  };
  for (const Slot& s : slots)
    for (int l = 0; l < lanes; l++) {
      long double v;
      if (s.kind == SlotKind::Ratio) v = s.num * cosine(s.a, l) / cosine(s.b, l);
      else { long double c, si; rt.get(int64_t(__int128(s.a) * k(l) % n), &c, &si); v = s.kind == SlotKind::Cos ? c : s.kind == SlotKind::Sin ? si : si / cosine(s.a, l); }
      if (dbl) { double x = double(v); t.insert(t.end(), reinterpret_cast<uint8_t*>(&x), reinterpret_cast<uint8_t*>(&x) + 8); }
      else { float x = float(v); t.insert(t.end(), reinterpret_cast<uint8_t*>(&x), reinterpret_cast<uint8_t*>(&x) + 4); }
    }
}

}  // namespace

void append_vector_slots(std::vector<uint8_t>& t, const std::vector<Slot>& slots, const Roots& rt, int64_t n, bool dbl, int64_t first) {
  const int W = vector_lanes(dbl);
  append_slots(t, slots, rt, n, dbl, W, [&](int l) { return first + shuf_lane(W, dbl, l); });
}

namespace {

// Fill in loop steps from absolute strides, generate code. tw_strides are in table rows.
struct AbsLoop { int64_t count, in, out, tw_rows; };
void build(Blob& b, Kern& k, bool dbl, std::vector<AbsLoop> loops) {
  const int W = vector_lanes(dbl);
  k.desc.loops.clear();
  int64_t in = 0, out = 0, tw = 0;                      // distance the inner loops have moved the pointers
  for (const AbsLoop& l : loops) {
    k.desc.loops.push_back({l.count, l.in - in, l.out - out, l.tw_rows - tw});
    in = l.count * l.in; out = l.count * l.out; tw = l.count * l.tw_rows;
  }
  const std::shared_ptr<const PassCode> made = cached_pass(dbl, W, k.desc);
  const PassCode& c = *made;
  k.stats = c.stats;
  k.code_off = b.add_code(c.code);
  k.cst_off = b.add_table(c.pool);
  const AbsLoop& o = loops.back();
  k.outer = o.count; k.outer_in = o.in; k.outer_out = o.out;
  k.outer_tw = o.tw_rows * int64_t(c.slots.size()) * (dbl ? 8 : 4) * (k.desc.tw == Tw::Vector ? W : 1);
  k.slots = c.slots;
}

}  // namespace

// ---------------------------------------------------------------- contiguous transform
//
// n = r1 r2 .. rp. Pass 0 transforms the m1 = n/r1 columns of an r1 x m1 matrix, 16 at a time, and writes column j as row j of tmp, r1 numbers padded to
// whole blocks. From then on lanes run over the first output digit k1, which is what the remaining passes need: their twiddles differ from lane to lane, the data
// never crosses lanes again. Middle passes work in place; the last pass writes X[k1 + r1 k2 + ...], contiguous in k1.
Row::Row(Blob& b, int64_t n, const RowOptions& o) {
  const int W = vector_lanes(o.dbl), vb = 64, cx = o.dbl ? 16 : 8, np = int(o.radices.size());
  const int64_t r1 = o.radices[0], m1 = n / r1, B = (r1 + W - 1) / W, row = B * 2 * vb;
  k_.resize(size_t(np));
  {
    Kern& k = k_[0];
    Pass& p = k.desc;
    p.radix = int(r1);
    p.in = In::Interleaved;
    p.in_stride = m1 * cx;
    p.swap_in = o.inverse;
    if (np == 1) { p.out = Out::Interleaved; p.out_stride = cx; p.in_lanes = p.out_lanes = 1; p.in_place = true; p.swap_out = o.inverse; }
    else { p.out = Out::SplitTransposed; p.out_stride = row; }
    if (m1 < W) p.in_lanes = int(m1);
    blocks0_ = std::max<int64_t>((m1 + W - 1) / W, 1);
    if ((o.prefetch & 1) && blocks0_ > 1) { p.prefetch_in = W * cx; p.prefetch_out = W * row; }
    build(b, k, o.dbl, {{blocks0_, W * cx, W * row, 0}});
    if (m1 > W && m1 % W) { tail0_ = true; tail0_in_ = (m1 - W) * cx; tail0_out_ = (m1 - W) * row; }
  }
  tmp_bytes_ = np == 1 ? 0 : size_t(std::max<int64_t>(m1, W) * row);
  direct_ = np == 2 && r1 % W == 0 && m1 >= W;
  int64_t s = r1, m = m1;                               // output digits so far; input positions left
  for (int t = 1; t < np; t++) {
    Kern& k = k_[size_t(t)];
    Pass& p = k.desc;
    const int64_t r = o.radices[size_t(t)], m2 = m / r;
    const bool mixed = (o.prefetch & 4) && r1 % W == 0;
    p.radix = int(r);
    p.tw = mixed ? Tw::Mixed : Tw::Vector;
    if (mixed) p.tw_n = s * r;
    p.in_stride = m2 * row;
    // Digits k2 .. kt seen so far select a group of rows; first digit = slowest in memory.
    std::vector<AbsLoop> loops;
    if (t == np - 1) {
      p.out = Out::Interleaved; p.out_stride = s * cx; p.swap_out = o.inverse; p.in_place = direct_;
      if (r1 % W) { p.out_lanes = int(r1 % W); p.out_lanes_last_only = true; }
      loops.push_back({B, 2 * vb, 2 * vb, 1});
      int64_t rows = r, outs = s, tw = B;
      for (int q = t - 1; q >= 1; q--) { int64_t rq = o.radices[size_t(q)]; outs /= rq; loops.push_back({rq, rows * row, outs * cx, tw}); rows *= rq; tw *= rq; }
    } else {
      p.in_place = true; p.out_stride = p.in_stride;
      loops.push_back({B, 2 * vb, 2 * vb, 1});
      loops.push_back({m2, row, row, 0});
      int64_t rows = m, tw = B;
      for (int q = t - 1; q >= 1; q--) { int64_t rq = o.radices[size_t(q)]; loops.push_back({rq, rows * row, rows * row, tw}); rows *= rq; tw *= rq; }
    }
    if ((o.prefetch & 2) && B > 1) { p.prefetch_in = 2 * vb; p.prefetch_out = 2 * vb; }
    build(b, k, o.dbl, loops);
    if (o.nt && t == np - 1 && r1 % W == 0) { nt_ = k; nt_.desc.nt = true; nt_.desc.in_place = false; nt_.desc.prefetch_out = 0; build(b, nt_, o.dbl, loops); }
    // Table rows in loop order: digit k2 slowest, block of k1 fastest.
    auto fill = [&](Kern& kern) {
      std::vector<uint8_t>& tab = b.table(&kern.tw_off);
      const int64_t N = s * r, groups = s / r1;
      Roots rt(N);
      for (int64_t g = 0; g < groups; g++) {
        int64_t K = 0, x = g, w = s;
        for (int q = t - 1; q >= 1; q--) { int64_t rq = o.radices[size_t(q)]; w /= rq; K += (x % rq) * w; x /= rq; }
        for (int64_t bl = 0; bl < B; bl++) append_slots(tab, kern.slots, rt, N, o.dbl, mixed ? 1 : W, [&](int l) { return K + (mixed ? bl * W : (bl * W + shuf_lane(W, o.dbl, l)) % r1); });
      }
    };
    fill(k);
    if (nt_.desc.nt) fill(nt_);
    s *= r; m = m2;
  }
}

// ---------------------------------------------------------------- column transform
//
// The same recursion with lanes = columns: no shuffles except the exchange of re/im with the outside, and twiddles are the same for all lanes (broadcast).
Col::Col(Blob& b, int64_t n, const ColOptions& o) {
  const int W = vector_lanes(o.dbl), vb = 64, np = int(o.radices.size());
  const int lanes = o.lanes == W ? 0 : o.lanes;
  k_.resize(size_t(np));
  int64_t s = 1, m = n;
  for (int t = 0; t < np; t++) {
    Kern& k = k_[size_t(t)];
    Pass& p = k.desc;
    const int64_t r = o.radices[size_t(t)], m2 = m / r;
    const bool first = t == 0, last = t == np - 1;
    p.radix = int(r);
    p.tw = first ? Tw::None : Tw::Broadcast;
    p.in = first ? In::Interleaved : In::Split;
    p.out = last ? Out::Interleaved : Out::Split;
    p.in_stride = first ? m2 * o.in_stride : m2 * 2 * vb;
    p.out_stride = last ? s * o.out_stride : m2 * 2 * vb;
    p.swap_in = first && o.inverse; p.swap_out = last && o.inverse;
    if (first) p.in_lanes = lanes;
    if (last) p.out_lanes = lanes;
    if (o.prefetch && !lanes) {
      const int64_t next = W * (o.dbl ? 16 : 8);
      const int hint = n * 2 * vb > 16384 ? 2 : 1;      // a tile of that size does not stay in the L1 cache until it is used
      if (first) { p.prefetch_in = next; p.prefetch_hint = hint; }
      if (last && o.in_stride != o.out_stride) p.prefetch_out = next;
    }
    p.in_place = !(first ^ last);                       // a single pass may be used in place, a middle pass is
    std::vector<AbsLoop> loops;
    if (!last || first) loops.push_back({m2, first ? o.in_stride : 2 * vb, last ? o.out_stride : 2 * vb, 0});
    int64_t rows = m, outs = s, tw = 1;
    for (int q = t - 1; q >= 0; q--) {
      const int64_t rq = o.radices[size_t(q)];
      outs /= rq;
      loops.push_back({rq, rows * 2 * vb, last ? outs * o.out_stride : rows * 2 * vb, tw});
      rows *= rq; tw *= rq;
    }
    build(b, k, o.dbl, loops);
    auto fill = [&](Kern& kern) {
      std::vector<uint8_t>& tab = b.table(&kern.tw_off);
      Roots rt(s * r);
      for (int64_t g = 0; g < s; g++) {
        int64_t K = 0, x = g, w = s;
        for (int q = t - 1; q >= 0; q--) { int64_t rq = o.radices[size_t(q)]; w /= rq; K += (x % rq) * w; x /= rq; }
        append_slots(tab, kern.slots, rt, s * r, o.dbl, 1, [&](int) { return K; });
      }
    };
    if (!first) fill(k);
    if (o.nt && last && !first && !lanes && o.out_stride % 64 == 0) { nt_ = k; nt_.desc.nt = true; nt_.desc.prefetch_out = 0; build(b, nt_, o.dbl, loops); fill(nt_); }
    s *= r; m = m2;
  }
  tmp_bytes_ = np == 1 ? 0 : size_t(n * 2 * vb);
}

// ---------------------------------------------------------------- stacks of short transforms

namespace {
// n = r1 r2 with both codelets of moderate size; r1 a multiple of `step`.
bool split_stack(int64_t n, int step, int* r1, int* r2) {
  double best = 1e300;
  for (int r = step; r <= 32; r += step) {
    if (n % r || n / r > 32 || n / r < 2 || r < 2) continue;
    const double c = butterfly_cost(r, false) / r + butterfly_cost(int(n / r), true) / double(n / r) + (r > 16 ? 0.5 : 0) + (n / r > 16 ? 0.5 : 0);
    if (c < best) { best = c; *r1 = r; *r2 = int(n / r); }
  }
  return best < 1e300;
}
}  // namespace

// Factors of a transform in registers: both at least half a vector, the first no larger than the second (its butterfly has no twiddles).
static bool split_short(int64_t n, bool dbl, int* r1, int* r2) {
  const int W = vector_lanes(dbl);
  if (n > 16 * W || n < W * W / 4 || (n & (n - 1))) return false;
  *r1 = W / 2;
  while (int64_t(*r1) * *r1 * 4 <= n) *r1 *= 2;
  *r2 = int(n / *r1);
  return short_group(dbl, W, *r1, *r2) > 0;
}
bool Stack::possible_short(int64_t n, bool dbl) { int a, b; return split_short(n, dbl, &a, &b); }

static Pass short_pass(int64_t n, bool dbl, bool inverse) {
  Pass p;
  split_short(n, dbl, &p.radix, &p.radix2);
  p.in = In::Interleaved; p.out = Out::Interleaved;
  p.swap_in = p.swap_out = inverse;
  p.in_place = true;
  return p;
}
Short::Short(Blob& b, int64_t n, bool dbl, bool inverse) {
  k_.desc = short_pass(n, dbl, inverse);
  build(b, k_, dbl, {{1, 0, 0, 0}});
}

bool Stack::possible(int64_t n, bool dbl, Kind kind) {
  if (!smooth(n) || n < (kind == Kind::Complex || dbl ? 2 : 4)) return false;
  if (n <= (kind == Kind::Complex ? 64 : 128)) return true;
  int a, b;
  return kind == Kind::Complex && n <= 256 && split_stack(n, dbl ? 1 : 2, &a, &b);
}

Stack::Stack(Blob& b, int64_t n, const StackOptions& o) {
  const int W = vector_lanes(o.dbl), cx = o.dbl ? 16 : 8;
  const int64_t cell = 128;
  const bool turn = o.inverse && o.kind == Kind::Complex;
  // Rows of the next group: 16 at a time are too many for the hardware prefetcher to follow.
  const int64_t ahead_in = o.prefetch ? W * o.in_dist : 0, ahead_out = o.prefetch ? W * o.out_dist : 0;
  width_ = W;
  if (o.how == Batch::Short) {
    k_.resize(1);
    Pass& p = k_[0].desc;
    p = short_pass(n, o.dbl, o.inverse);
    width_ = short_group(o.dbl, W, p.radix, p.radix2);
    p.in_stride = o.in_dist; p.out_stride = o.out_dist;
    if (o.prefetch) { p.prefetch_in = width_ * o.in_dist; p.prefetch_out = width_ * o.out_dist; }
    build(b, k_[0], o.dbl, {{1, width_ * o.in_dist, width_ * o.out_dist, 0}});
    if (o.nt && o.out_dist % 64 == 0) { nt_ = k_[0]; nt_.desc.nt = true; nt_.desc.prefetch_out = 0; build(b, nt_, o.dbl, {{1, width_ * o.in_dist, width_ * o.out_dist, 0}}); }
    return;
  }
  if (n <= 64 || o.kind != Kind::Complex) {
    k_.resize(1);
    Pass& p = k_[0].desc;
    p.radix = int(n);
    p.in = o.kind == Kind::Complex ? In::Rows : o.kind == Kind::RealToHalf ? In::RowsReal : In::RowsHalf;
    p.out = o.kind == Kind::Complex ? Out::Rows : o.kind == Kind::RealToHalf ? Out::RowsHalf : Out::RowsReal;
    p.in_stride = o.in_dist; p.out_stride = o.out_dist;
    p.swap_in = p.swap_out = turn;
    p.prefetch_in = ahead_in; p.prefetch_out = ahead_out;
    build(b, k_[0], o.dbl, {{1, W * o.in_dist, W * o.out_dist, 0}});
    return;
  }
  int r1 = 0, r2 = 0;
  const int q = o.dbl ? 1 : 2, line = 64 / cx;          // points in 128 bits, in a cache line
  split_stack(n, q, &r1, &r2);
  k_.resize(4);
  group_in_ = W * o.in_dist; group_out_ = W * o.out_dist;
  tmp_bytes_ = size_t(n * cell);
  {
    Pass& p = k_[0].desc;                               // point j of every transform -> cell j
    const int R = n % line == 0 ? line : q;
    p.identity = true;
    p.radix = R; p.in = In::Rows; p.out = Out::Split;
    p.in_stride = o.in_dist; p.out_stride = cell;
    p.swap_in = turn;
    if (R == line) p.prefetch_in = ahead_in;
    build(b, k_[0], o.dbl, {{n / R, R * cx, R * cell, 0}});
  }
  {
    Pass& p = k_[1].desc;
    p.radix = r1; p.in_place = true;
    p.in_stride = p.out_stride = r2 * cell;
    build(b, k_[1], o.dbl, {{r2, cell, cell, 0}});
  }
  {
    Kern& k = k_[2];                                    // cell k1 r2 + k2 becomes X[k1 + r1 k2]
    Pass& p = k.desc;
    p.radix = r2; p.in_place = true; p.tw = Tw::Broadcast;
    p.in_stride = p.out_stride = cell;
    build(b, k, o.dbl, {{r1, r2 * cell, r2 * cell, 1}});
    std::vector<uint8_t>& tab = b.table(&k.tw_off);
    Roots rt(n);
    for (int64_t k1 = 0; k1 < r1; k1++) append_slots(tab, k.slots, rt, n, o.dbl, 1, [&](int) { return k1; });
  }
  {
    Pass& p = k_[3].desc;
    const int R = r1 % line == 0 ? line : q;
    p.identity = true;
    p.radix = R; p.in = In::Split; p.out = Out::Rows;
    p.in_stride = r2 * cell; p.out_stride = o.out_dist;
    p.swap_out = turn;
    if (R == line) p.prefetch_out = ahead_out;
    build(b, k_[3], o.dbl, {{r2, cell, r1 * cx, 0}, {r1 / R, R * r2 * cell, R * cx, 0}});
  }
}

// ---------------------------------------------------------------- large transform

Big::Big(Blob& b, int64_t n, const BigOptions& o) {
  const int W = vector_lanes(o.dbl), vb = 64, na = int(o.a.size()), nb = int(o.b.size());
  const int64_t cell = 2 * vb;                          // one vector of complex numbers
  cx_ = o.dbl ? 16 : 8;
  n1_ = 1; n2_ = 1;
  for (int r : o.a) n1_ *= r;
  for (int r : o.b) n2_ *= r;
  rows_ = n1_ / W;
  pitch_ = (n2_ + 5) * cell;                            // the extra cells keep rows from competing for the same cache sets
  tiles_a_ = (n2_ + W - 1) / W;
  const int64_t r1 = o.a[0], B = r1 / W, m1 = n1_ / r1, row = B * cell;
  a_.resize(size_t(na));
  {
    Kern& k = a_[0];
    Pass& p = k.desc;
    p.radix = int(r1);
    p.in = In::Interleaved; p.out = Out::SplitTransposed;
    p.in_stride = m1 * n2_ * cx_;
    p.swap_in = o.inverse;
    if (n * cx_ > (1 << 19)) { p.prefetch_in = W * cx_; p.prefetch_hint = 1; }  // the next tile
    if (na == 1) { p.out_stride = cell; p.out_block = pitch_; } else p.out_stride = row;
    build(b, k, o.dbl, {{m1, n2_ * cx_, W * row, 0}});
  }
  int64_t s = r1, m = m1;
  for (int t = 1; t < na; t++) {
    Kern& k = a_[size_t(t)];
    Pass& p = k.desc;
    const int64_t r = o.a[size_t(t)], m2 = m / r;
    const bool last = t == na - 1;
    p.radix = int(r);
    p.tw = Tw::Vector;
    p.in_stride = m2 * W * row;
    std::vector<AbsLoop> loops;
    if (last) {
      p.out_stride = s / W * pitch_;
      p.nt = o.nt_tmp;
      loops.push_back({B, cell, pitch_, 1});
      loops.push_back({W, row, cell, 0});
      int64_t rows = r * W, outs = s / W, tw = B;
      for (int q = t - 1; q >= 1; q--) { const int64_t rq = o.a[size_t(q)]; outs /= rq; loops.push_back({rq, rows * row, outs * pitch_, tw}); rows *= rq; tw *= rq; }
    } else {
      p.in_place = true; p.out_stride = p.in_stride;
      loops.push_back({B, cell, cell, 1});
      loops.push_back({m2 * W, row, row, 0});
      int64_t rows = m * W, tw = B;
      for (int q = t - 1; q >= 1; q--) { const int64_t rq = o.a[size_t(q)]; loops.push_back({rq, rows * row, rows * row, tw}); rows *= rq; tw *= rq; }
    }
    build(b, k, o.dbl, loops);
    std::vector<uint8_t>& tab = b.table(&k.tw_off);
    Roots rt(s * r);
    for (int64_t g = 0; g < s / r1; g++) {
      int64_t K = 0, x = g, w = s;
      for (int q = t - 1; q >= 1; q--) { const int64_t rq = o.a[size_t(q)]; w /= rq; K += (x % rq) * w; x /= rq; }
      for (int64_t bl = 0; bl < B; bl++) append_slots(tab, k.slots, rt, s * r, o.dbl, W, [&](int l) { return K + bl * W + shuf_lane(W, o.dbl, l); });
    }
    s *= r; m = m2;
  }
  if (na > 1) buf_bytes_ = size_t(m1 * W * row);

  for (int variant = 0; variant < (o.nt_out ? 2 : 1); variant++) {
    std::vector<Kern>& v = variant ? bnt_ : b_;
    v.resize(size_t(nb));
    s = 1; m = n2_;
    for (int t = 0; t < nb; t++) {
      Kern& k = v[size_t(t)];
      if (variant && t < nb - 1) { k = b_[size_t(t)]; s *= o.b[size_t(t)]; m /= o.b[size_t(t)]; continue; }
      Pass& p = k.desc;
      const int64_t r = o.b[size_t(t)], m2 = m / r;
      const bool first = t == 0, last = t == nb - 1;
      p.radix = int(r);
      p.tw = Tw::Mixed;
      p.tw_n = n1_ * s * r;
      p.in_stride = m2 * cell;
      p.out = last ? Out::Interleaved : Out::Split;
      p.out_stride = last ? n1_ * s * cx_ : m2 * cell;
      p.swap_out = last && o.inverse;
      p.in_place = !first && !last;
      p.nt = last && variant;
      if (last && !variant && n * cx_ > (1 << 19)) p.prefetch_out = W * cx_;
      std::vector<AbsLoop> loops;
      if (!last) loops.push_back({m2, cell, cell, 0});
      int64_t rows = m, outs = n1_ * s, tw = 1;
      for (int q = t - 1; q >= 0; q--) {
        const int64_t rq = o.b[size_t(q)];
        outs /= rq;
        loops.push_back({rq, rows * cell, last ? outs * cx_ : rows * cell, tw});
        rows *= rq; tw *= rq;
      }
      if (loops.empty()) loops.push_back({1, 0, 0, 1});
      build(b, k, o.dbl, loops);
      std::vector<uint8_t>& tab = b.table(&k.tw_off);
      Roots rt(p.tw_n);
      for (int64_t kb = 0; kb < rows_; kb++)
        for (int64_t g = 0; g < s; g++) {
          int64_t K = 0, x = g, w = s;
          for (int q = t - 1; q >= 0; q--) { const int64_t rq = o.b[size_t(q)]; w /= rq; K += (x % rq) * w; x /= rq; }
          append_slots(tab, k.slots, rt, p.tw_n, o.dbl, 1, [&](int) { return kb * W + n1_ * K; });
        }
      s *= r; m = m2;
    }
  }
  if (nb > 1) buf_bytes_ = std::max(buf_bytes_, size_t(n2_ * cell));
}

void Big::run_a(int64_t b, int64_t e, const uint8_t* in, uint8_t* tmp, uint8_t* buf) const {
  const int64_t W = cx_ == 16 ? 8 : 16;
  const size_t na = a_.size();
  for (int64_t t = b; t < e; t++) {
    const int64_t j = std::min(t * W, n2_ - W);         // the last tile may overlap the one before it
    uint8_t* dst = tmp + j * 128;
    for (size_t p = 0; p < na; p++) a_[p].run(p == 0 ? in + j * cx_ : buf, p + 1 == na ? dst : buf, 0, a_[p].outer);
  }
}

void Big::run_b(int64_t b, int64_t e, const uint8_t* tmp, uint8_t* out, uint8_t* buf) const {
  const int64_t W = cx_ == 16 ? 8 : 16;
  const std::vector<Kern>& v = !bnt_.empty() && reinterpret_cast<uintptr_t>(out) % 64 == 0 ? bnt_ : b_;
  const size_t nb = v.size();
  int64_t groups[4] = {1};
  for (size_t p = 1; p < nb; p++) groups[p] = groups[p - 1] * v[p - 1].desc.radix;
  for (int64_t kb = b; kb < e; kb++)
    for (size_t p = 0; p < nb; p++) {
      const Kern& k = v[p];
      const int64_t row_bytes = int64_t(k.slots.size()) * (cx_ / 2);
      k.fn(p == 0 ? tmp + kb * pitch_ : buf, p + 1 == nb ? out + kb * W * cx_ : buf, k.tw + kb * groups[p] * row_bytes, k.cst, k.outer, 1);
    }
}

// ---------------------------------------------------------------- choice of radices

bool smooth(int64_t n) {
  if (n < 1) return false;
  for (int p : {2, 3, 5, 7, 11, 13}) while (n % p == 0) n /= p;
  return n == 1;
}

namespace {
// Operations of an r-point butterfly per column, without and with twiddles (both counted by the graph builder).
double butterfly_cost(int r, bool tw) {
  double ops = 0;
  int n = r;
  for (int p : {13, 11, 7, 5, 3}) while (n % p == 0) { int h = (p - 1) / 2; ops += double(r) / p * 2 * (4 * h + h + h * h + h * (h - 1)) ; n /= p; }
  if (n > 1) { double l = std::log2(double(n)); ops += r * 2 * l + (l > 2 ? r * 0.28 * (l - 2) : 0); }
  return ops + (tw ? 2.0 * (r - 1) : 0);
}
void split(int64_t n, bool dbl, bool row, std::vector<int>& cur, std::vector<std::vector<int>>& out) {
  if (n == 1) { out.push_back(cur); return; }
  if (cur.size() >= 4) return;
  for (int r = 2; r <= 64; r++) if (n % r == 0 && smooth(r)) { cur.push_back(r); split(n / r, dbl, row, cur, out); cur.pop_back(); }
}
}  // namespace

static std::vector<std::vector<int>> ranked_plans(int64_t n, bool dbl, bool row, size_t max, double* best_cost) {
  std::vector<std::vector<int>> all;
  std::vector<int> cur;
  if (n == 1) return {{1}};
  split(n, dbl, row, cur, all);
  const int W = vector_lanes(dbl);
  auto cost = [&](const std::vector<int>& v) {
    double c = 0;
    const double mem = double(n) * (dbl ? 16 : 8) > 24576 ? 3.0 : 1.0;
    for (size_t t = 0; t < v.size(); t++) {
      const int r = v[t];
      double ops = butterfly_cost(r, t > 0) / r + 4.0 + 2.5 * mem;  // per point and lane: arithmetic, loads and stores, memory
      if (r > 32) ops += 1.0;                           // spills
      double fill = 1;
      if (row) {
        if (v.size() == 1) fill = 1.0 / W;
        else {
          const int64_t lanes = t == 0 ? n / r : v[0], blocks = (lanes + W - 1) / W;
          fill = double(lanes) / double(blocks * W);
          if (t == 0) ops += dbl ? 1.0 : 2.0;           // transposition
        }
      }
      c += ops / fill;
    }
    return c;
  };
  std::vector<std::pair<double, size_t>> order;
  for (size_t i = 0; i < all.size(); i++) order.push_back({cost(all[i]), i});
  std::sort(order.begin(), order.end());
  if (best_cost && !order.empty()) *best_cost = order[0].first;
  std::vector<std::vector<int>> best;
  for (auto& [c, i] : order) { if (best.size() >= max) break; best.push_back(all[i]); }
  return best;
}

std::vector<std::vector<int>> radix_plans(int64_t n, bool dbl, bool row, size_t max) { return ranked_plans(n, dbl, row, max, nullptr); }
double plan_cost(int64_t n, bool dbl) {
  double c = 1e300;
  if (n > 1) ranked_plans(n, dbl, true, 1, &c);
  return c * double(n);
}

}  // namespace gw::fft
