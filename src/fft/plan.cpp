#include "fft/fft.h"

#include <immintrin.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>

#include "base/cpu.h"
#include "base/env.h"
#include "fft/line.h"
#include "fft/tune.h"
#include "runtime/arena.h"
#include "runtime/pool.h"

namespace gw::fft {
namespace {

size_t up64(size_t n) { return (n + 63) & ~size_t(63); }
bool is_dbl(Type t) { return t >= Type::Z2Z; }
bool is_r2c(Type t) { return t == Type::R2C || t == Type::D2Z; }
bool is_c2r(Type t) { return t == Type::C2R || t == Type::Z2D; }

struct LoopDim { int64_t n, is, os; int axis = -1; };  // strides in bytes; which axis of the transform it is (rank = batch)

// A parallel loop. jobs are independent.
struct Stage {
  int64_t jobs = 0;
  double ns = 0;                                        // estimated time of all jobs on one core
  size_t scratch = 0;                                   // bytes per slot
  std::function<void(int64_t b, int64_t e, const uint8_t* in, uint8_t* out, uint8_t* tmp, uint8_t* scratch)> run;
  std::string name;
  std::vector<LoopDim> outer;                           // the jobs are the elements of these loops (first = slowest) times something inside
  double bytes = 0;                                     // of the data
};

// Two stages that share their outer loops, which do not touch each other's data, run one outer element after the other: what the first stage leaves in the
// cache is still there for the second.
bool fuse(const Stage& a, const Stage& b, uint32_t slots, Stage* out) {
  int64_t shared = 1;
  size_t k = 0;
  std::vector<LoopDim> common;
  for (; k < a.outer.size() && k < b.outer.size() && a.outer[k].axis == b.outer[k].axis && a.outer[k].n == b.outer[k].n; k++) { shared *= a.outer[k].n; common.push_back(a.outer[k]); }
  if (shared < 2 || a.bytes / double(shared) > double(1 << 20)) return false;
  if (slots > 1 && shared < 4 * int64_t(slots) && a.ns + b.ns > 5e4) return false;  // too few pieces to share out
  const int64_t ja = a.jobs / shared, jb = b.jobs / shared;
  out->jobs = shared;
  out->ns = a.ns + b.ns;
  out->scratch = std::max(a.scratch, b.scratch);
  out->name = "[" + a.name + ", " + b.name + "]";
  out->outer = common;
  out->bytes = a.bytes;
  out->run = [ja, jb, x = a.run, y = b.run](int64_t from, int64_t to, const uint8_t* in, uint8_t* dst, uint8_t* tmp, uint8_t* sc) {
    for (int64_t j = from; j < to; j++) { x(j * ja, (j + 1) * ja, in, dst, tmp, sc); y(j * jb, (j + 1) * jb, in, dst, tmp, sc); }
  };
  return true;
}

// Results of at least this size are written around the caches where possible.
constexpr double kStreamBytes = 8 << 20;                // (not in several dimensions: there the next stage wants the results in the cache)
constexpr int64_t kTiledBytes = 4 << 20;               // see Builder::tiled
void store_fence() { asm volatile("sfence" ::: "memory"); }

double line_ns(int64_t n, bool dbl) { double l = 1; for (int64_t m = n; m > 1; m /= 2) l += 1; return 5.0 * double(n) * l / (dbl ? 25.0 : 50.0) + 5; }

// Everything one direction of a plan needs.
struct Program {
  Blob blob;
  std::vector<std::unique_ptr<Line>> lines;
  std::vector<std::unique_ptr<Col>> cols;
  std::vector<std::unique_ptr<Stack>> stacks;
  std::vector<std::unique_ptr<Big>> bigs;
  std::vector<std::unique_ptr<RealStep>> steps;
  std::vector<Stage> stages;                            // run in order ...
  std::vector<LoopDim> repeat;                          // ... for every element of these loops (large transforms, one after the other)
  size_t tmp = 0;                                       // shared scratch
  std::string text;

  bool finish() {
    if (!blob.commit()) return false;
    for (auto& x : lines) x->resolve(blob);
    for (auto& x : cols) x->resolve(blob);
    for (auto& x : stacks) x->resolve(blob);
    for (auto& x : bigs) x->resolve(blob);
    for (auto& x : steps) x->resolve(blob);
    for (const Stage& s : stages) text += (text.empty() ? "" : "; ") + s.name;
    return true;
  }
};

enum class Side : uint8_t { In, Out, Tmp };

class Builder {
 public:
  Builder(Program& p, const Desc& d, uint32_t flags, bool inverse)
      : slots((flags & kSerial) ? 1 : rt::num_slots()), p(p), d(d), dbl(is_dbl(d.type)), inverse(inverse), portable((flags & kPortable) || isa() < Isa::Avx512Base), measure(flags & kMeasure), no_tiles(flags & kNoTiles) {}

  void build() {
    const int64_t re = dbl ? 8 : 4, cx = 2 * re;
    const bool r2c = is_r2c(d.type), c2r = is_c2r(d.type);
    const int rank = int(d.rank), last = rank - 1;
    const int64_t half = d.n[last] / 2 + 1;
    const int64_t ie = r2c ? re : cx, oe = c2r ? re : cx;
    std::vector<LoopDim> ax;                            // all axes, then the batch; bytes
    for (int a = 0; a < rank; a++) ax.push_back({d.n[a], d.istride[a] * ie, d.ostride[a] * oe, a});
    ax.push_back({d.batch, d.idist * ie, d.odist * oe, rank});

    if (rank == 1 && big(ax, r2c, c2r, ie, oe)) return;
    if (rank > 1 && !c2r && tiled(ax, r2c)) return;

    if (c2r) {
      if (rank == 1) { lines(ax, last, Side::In, Side::Out, true); return; }
      // Complex axes first, into a compact temporary spectrum, because the input must survive.
      std::vector<LoopDim> t = ax;
      t[size_t(last)].n = half;
      std::vector<int64_t> ts(size_t(rank) + 1);
      int64_t s = cx;
      for (int a = last; a >= 0; a--) { ts[size_t(a)] = s; s *= t[size_t(a)].n; if (a == last) s = (s + 63) & ~int64_t(63); }
      ts[size_t(rank)] = s;
      p.tmp = size_t(s * d.batch);
      for (size_t a = 0; a < t.size(); a++) t[a].os = ts[a];
      Side src = Side::In;
      for (int a = last - 1; a >= 0; a--) { axis(t, a, src, Side::Tmp); src = Side::Tmp; for (size_t i = 0; i < t.size(); i++) t[i].is = ts[i]; }
      for (size_t a = 0; a < ax.size(); a++) ax[a].is = ts[a];
      lines(ax, last, Side::Tmp, Side::Out, true);
      return;
    }
    if (r2c) { lines(ax, last, Side::In, Side::Out, true); ax[size_t(last)].n = half; }
    else axis(ax, last, Side::In, Side::Out);
    for (LoopDim& x : ax) x.is = x.os;
    for (int a = last - 1; a >= 0; a--) axis(ax, a, Side::Out, Side::Out);
  }

  uint32_t slots;

 private:
  Program& p;
  const Desc& d;
  bool dbl, inverse, portable, measure, no_tiles;

  static const uint8_t* src(Side s, const uint8_t* in, uint8_t* out, uint8_t* tmp) { return s == Side::In ? in : s == Side::Out ? out : tmp; }
  static uint8_t* dst(Side s, uint8_t* out, uint8_t* tmp) { return s == Side::Out ? out : tmp; }

  // Position of job j in a set of loops, last loop fastest.
  static void locate(const std::vector<LoopDim>& l, int64_t j, int64_t* is, int64_t* os) {
    for (size_t i = l.size(); i-- > 0;) { const int64_t x = j % l[i].n; j /= l[i].n; *is += x * l[i].is; *os += x * l[i].os; }
  }

  // Complex transforms along one axis, in whatever way suits the layout.
  void axis(const std::vector<LoopDim>& ax, int a, Side from, Side to) {
    const int64_t cx = dbl ? 16 : 8, W = 128 / cx;
    const LoopDim& t = ax[size_t(a)];
    if (t.n == 1 && from == to) return;
    if (!portable && smooth(t.n) && !(t.is == cx && t.os == cx)) {
      // Lanes along another axis with unit stride on both sides, longest first.
      int best = -1;
      for (size_t i = 0; i < ax.size(); i++) if (int(i) != a && ax[i].is == cx && ax[i].os == cx && ax[i].n >= W / 2 && (best < 0 || ax[i].n > ax[size_t(best)].n)) best = int(i);
      const int64_t reach = t.n * std::max(t.is, t.os);     // offsets are 32-bit displacements
      if (best >= 0 && reach < (int64_t(1) << 31) - (1 << 20) && t.n <= (1 << 24)) { columns(ax, a, best, from, to); return; }
    }
    lines(ax, a, from, to, false);
  }

  void columns(const std::vector<LoopDim>& ax, int a, int lane_axis, Side from, Side to) {
    const int64_t cx = dbl ? 16 : 8, W = 128 / cx;
    const LoopDim &t = ax[size_t(a)], &l = ax[size_t(lane_axis)];
    const int64_t full = l.n / W, rem = l.n % W, tiles = full + (rem != 0);
    ColOptions o;
    o.dbl = dbl; o.inverse = inverse; o.in_stride = t.is; o.out_stride = t.os;
    o.radices = choose_col(t.n, dbl, measure);
    double rest = 1;
    for (size_t i = 0; i < ax.size(); i++) if (int(i) != a) rest *= double(ax[i].n);
    o.prefetch = rest * double(t.n * cx) > double(64 << 10);
    const Col *main = nullptr, *tail = nullptr;
    if (full) { p.cols.push_back(std::make_unique<Col>(p.blob, t.n, o)); main = p.cols.back().get(); }
    if (rem) { o.lanes = int(rem); p.cols.push_back(std::make_unique<Col>(p.blob, t.n, o)); tail = p.cols.back().get(); }
    std::vector<LoopDim> loops;
    if (lane_axis != int(ax.size()) - 1) loops.push_back(ax.back());  // the batch is the outer loop
    for (size_t i = 0; i + 1 < ax.size(); i++) if (int(i) != a && int(i) != lane_axis) loops.push_back(ax[i]);
    int64_t outer = 1;
    for (const LoopDim& x : loops) outer *= x.n;
    Stage s;
    s.outer = loops;
    s.bytes = double(outer * l.n) * double(t.n * cx);
    s.jobs = outer * tiles;
    s.scratch = main ? main->tmp_bytes() : tail->tmp_bytes();
    s.ns = double(outer * l.n) * line_ns(t.n, dbl);
    s.name = "columns " + std::to_string(t.n) + " (";
    for (size_t i = 0; i < o.radices.size(); i++) s.name += (i ? "x" : "") + std::to_string(o.radices[i]);
    s.name += ")";
    s.run = [=](int64_t b, int64_t e, const uint8_t* in, uint8_t* out, uint8_t* tmp, uint8_t* sc) {
      const uint8_t* x = src(from, in, out, tmp);
      uint8_t* y = dst(to, out, tmp);
      for (int64_t j = b; j < e; j++) {
        const int64_t tile = j % tiles;
        int64_t io = tile * W * cx, oo = io;
        locate(loops, j / tiles, &io, &oo);
        (tile < full ? main : tail)->run(x + io, y + oo, sc);
      }
    };
    p.stages.push_back(std::move(s));
  }

  // One line at a time; strided data is copied to a contiguous buffer and back.
  void lines(const std::vector<LoopDim>& ax, int a, Side from, Side to, bool real) {
    const int64_t re = dbl ? 8 : 4, cx = 2 * re;
    const LoopDim t = ax[size_t(a)];
    const int64_t ie = real && !inverse ? re : cx, oe = real && inverse ? re : cx;
    const int64_t in_n = real && inverse ? t.n / 2 + 1 : t.n, out_n = real && !inverse ? t.n / 2 + 1 : t.n;
    LineOptions o;
    o.dbl = dbl; o.inverse = inverse; o.portable = portable; o.measure = measure;
    double lines_total = double(ax.back().n);
    for (size_t i = 0; i + 1 < ax.size(); i++) if (int(i) != a) lines_total *= double(ax[i].n);
    const bool stream = o.nt = d.rank == 1 && from != to && to == Side::Out && t.os == oe && lines_total * double(out_n * oe) >= kStreamBytes;
    p.lines.push_back(real ? make_real_line(p.blob, t.n, o) : make_complex_line(p.blob, t.n, o));
    const Line* line = p.lines.back().get();
    const bool pack = t.is != ie && in_n > 1, unpack = t.os != oe && out_n > 1;
    std::vector<LoopDim> loops;
    // The batch is the outer loop unless its distance is the smallest.
    loops.push_back(ax.back());
    for (size_t i = 0; i + 1 < ax.size(); i++) if (int(i) != a) loops.push_back(ax[i]);
    if (!portable && !pack && !unpack && stacked(loops, t.n, from, to, real, ie, oe, line)) return;
    const size_t line_scratch = up64(line->scratch()), in_bytes = up64(size_t(in_n * ie)), out_bytes = up64(size_t(out_n * oe));
    Stage s;
    s.jobs = 1;
    for (const LoopDim& x : loops) s.jobs *= x.n;
    s.outer = loops;
    s.bytes = double(s.jobs) * double(std::max(in_n * ie, out_n * oe));
    s.scratch = line_scratch + (pack ? in_bytes : 0) + (unpack ? out_bytes : 0);
    s.ns = double(s.jobs) * line_ns(t.n, dbl) * (real ? 0.6 : 1.0);
    s.name = "lines " + std::to_string(t.n) + " (" + line->name() + (pack || unpack ? ", copied" : "") + ")";
    const auto copy = [](const uint8_t* x, int64_t xs, uint8_t* y, int64_t ys, int64_t n, int64_t elt) {
      if (elt == 4) for (int64_t i = 0; i < n; i++) memcpy(y + i * ys, x + i * xs, 4);
      else if (elt == 8) for (int64_t i = 0; i < n; i++) memcpy(y + i * ys, x + i * xs, 8);
      else for (int64_t i = 0; i < n; i++) memcpy(y + i * ys, x + i * xs, 16);
    };
    s.run = [=](int64_t b, int64_t e, const uint8_t* in, uint8_t* out, uint8_t* tmp, uint8_t* sc) {
      const uint8_t* x = src(from, in, out, tmp);
      uint8_t* y = dst(to, out, tmp);
      uint8_t *pb = sc + line_scratch, *ub = pb + (pack ? in_bytes : 0);
      for (int64_t j = b; j < e; j++) {
        int64_t io = 0, oo = 0;
        locate(loops, j, &io, &oo);
        const uint8_t* li = x + io;
        uint8_t* lo = y + oo;
        if (pack) { copy(li, t.is, pb, ie, in_n, ie); li = pb; }
        line->run(li, unpack ? ub : lo, sc, stream && li != lo);
        if (unpack) copy(ub, oe, lo, t.os, out_n, oe);
      }
      if (stream) store_fence();
    };
    p.stages.push_back(std::move(s));
  }

  // Many short contiguous transforms: a vector of them at a time. `line` does what is left over.
  bool stacked(std::vector<LoopDim> loops, int64_t n, Side from, Side to, bool real, int64_t ie, int64_t oe, const Line* line) {
    const int64_t lanes = dbl ? 8 : 16, cx = dbl ? 16 : 8;
    const Kind kind = !real ? Kind::Complex : inverse ? Kind::HalfToReal : Kind::RealToHalf;
    // Longer real transforms: complex ones of half the length and a separate step.
    const bool halves = real && !Stack::possible(n, dbl, kind) && n % 2 == 0 && n / 2 + 1 >= lanes;
    if (real && !halves && !Stack::possible(n, dbl, kind)) return false;
    const Batch how = real && !halves ? Batch::Lanes : choose_batch(halves ? n / 2 : n, dbl, measure);
    if (how == Batch::Lines) return false;
    int best = -1;                                      // the transforms closest to each other
    for (size_t i = 0; i < loops.size(); i++)
      if (loops[i].n >= (how == Batch::Short ? 2 : lanes) && std::max(loops[i].is, loops[i].os) < (int64_t(1) << 26) && (best < 0 || loops[i].is < loops[size_t(best)].is)) best = int(i);
    if (best < 0) return false;
    const LoopDim l = loops[size_t(best)];
    loops.erase(loops.begin() + best);
    const int64_t h = n / 2, side = int64_t(up64(size_t((h + 1) * cx)));  // c2r: a group of spectra after the real step
    StackOptions o;
    o.dbl = dbl; o.inverse = inverse; o.kind = halves ? Kind::Complex : kind; o.how = how; o.in_dist = halves && inverse ? side : l.is; o.out_dist = l.os;
    double total = double(l.n) * double(l.is + l.os);
    for (const LoopDim& x : loops) total *= double(x.n);
    o.prefetch = total > 48 << 10 && !(halves && inverse);
    o.nt = d.rank == 1 && !halves && from != to && to == Side::Out && total * double(l.os) / double(l.is + l.os) >= kStreamBytes;
    p.stacks.push_back(std::make_unique<Stack>(p.blob, halves ? h : n, o));
    const Stack* st = p.stacks.back().get();
    const int64_t W = st->width();
    const RealStep* step = nullptr;
    if (halves) { p.steps.push_back(std::make_unique<RealStep>(p.blob, h, dbl, inverse)); step = p.steps.back().get(); }
    const int64_t full = l.n / W, groups = (l.n + W - 1) / W;
    Stage s;
    s.jobs = groups;
    for (const LoopDim& x : loops) s.jobs *= x.n;
    s.outer = loops;
    s.bytes = double(s.jobs * W) * double(n) * double(real ? cx / 2 : cx);
    s.scratch = up64(std::max(line->scratch(), st->tmp_bytes() + (halves && inverse ? size_t(side * W) : 0)));
    s.ns = double(s.jobs * W) * line_ns(n, dbl) * (real ? 0.6 : 1.0);
    s.name = std::string(real ? "real " : "") + "stacks " + std::to_string(n) + (how == Batch::Short ? " in registers" : "") + (halves ? " via half length" : "");
    const bool stream = o.nt && st->can_stream();
    if (stream) s.name += ", streamed";
    // k groups of W transforms.
    const auto work = [=, inv = inverse](const uint8_t* x, uint8_t* y, int64_t k, uint8_t* sc) {
      if (!halves) { st->run(x, y, k, sc, stream && x != y); return; }
      for (int64_t g = 0; g < k; g++, x += W * l.is, y += W * l.os) {
        if (inv) {
          uint8_t* z = sc + up64(st->tmp_bytes());
          for (int64_t t = 0; t < W; t++) step->run(0, step->blocks(), x + t * l.is, z + t * side);
          st->run(z, y, 1, sc);
        } else {
          st->run(x, y, 1, sc);
          for (int64_t t = 0; t < W; t++) { uint8_t* z = y + t * l.os; memcpy(z + h * cx, z, size_t(cx)); step->run(0, step->blocks(), z, z); }
        }
      }
    };
    s.run = [=, inv = inverse](int64_t b, int64_t e, const uint8_t* in, uint8_t* out, uint8_t* tmp, uint8_t* sc) {
      const uint8_t* x = src(from, in, out, tmp);
      uint8_t* y = dst(to, out, tmp);
      for (int64_t j = b; j < e;) {
        const int64_t g = j % groups;
        int64_t io = 0, oo = 0;
        locate(loops, j / groups, &io, &oo);
        if (g < full) {
          const int64_t k = std::min(e - j, full - g);
          work(x + io + g * W * l.is, y + oo + g * W * l.os, k, sc);
          j += k;
        } else {
          // Out of place, the last W transforms are done again together with the rest. Another thread may be writing some of them, which is harmless only if
          // nothing but final results is ever stored.
          if (x != y && !(halves && !inv)) work(x + io + (l.n - W) * l.is, y + oo + (l.n - W) * l.os, 1, sc);
          else for (int64_t i = full * W; i < l.n; i++) line->run(x + io + i * l.is, y + oo + i * l.os, sc);
          j++;
        }
      }
      if (stream) store_fence();
    };
    p.stages.push_back(std::move(s));
    return true;
  }

  // Two and three dimensions, larger than the caches. Along the slowest axis neighbouring elements are far apart, often by a multiple of a cache's way: they compete
  // for a few cache sets and the hardware prefetcher does not follow. So the slabs (everything but the slowest axis) are transformed one by one in private
  // memory and then dealt out to tiles, one vector of columns each, contiguous in memory; the last trip reads tile by tile and writes the result around the cache.
  bool tiled(const std::vector<LoopDim>& ax, bool r2c) {
    const int64_t cx = dbl ? 16 : 8, W = 128 / cx, cell = 128, n0 = ax[0].n;
    const int last = int(d.rank) - 1;
    if (portable || no_tiles || n0 < 16 || !smooth(n0)) return false;
    int64_t slab = cx;                                  // bytes
    for (int a = last; a > 0; a--) {
      if (ax[size_t(a)].os != slab) return false;
      slab *= a == last && r2c ? ax[size_t(a)].n / 2 + 1 : ax[size_t(a)].n;
    }
    if (slab * n0 < kTiledBytes || slab > (1 << 20) || slab < 4 * cell || ax[0].os < slab || ax[0].os * n0 >= (int64_t(1) << 31) - (1 << 20)) return false;
    std::vector<LoopDim> one = ax;
    one.back().n = 1;
    if (r2c) { lines(one, last, Side::In, Side::Out, true); one[size_t(last)].n = ax[size_t(last)].n / 2 + 1; }
    else axis(one, last, Side::In, Side::Out);
    for (LoopDim& x : one) x.is = x.os;
    for (int a = last - 1; a > 0; a--) axis(one, a, Side::Out, Side::Out);
    std::vector<Stage> inner = std::move(p.stages);
    p.stages.clear();
    size_t scratch = 0;
    Stage s;
    for (const Stage& x : inner) {
      size_t i = 0;
      while (i < x.outer.size() && x.outer[i].n == 1) i++;
      if (i == x.outer.size() || x.outer[i].axis != 0) return false;  // lanes run along the slowest axis: not separable into slabs
      scratch = std::max(scratch, up64(x.scratch));
      s.ns += x.ns;
      s.name += (s.name.empty() ? "[" : ", ") + x.name;
    }
    const int64_t os = ax[0].os, full = slab / cell, rest = slab % cell, tiles = full + (rest != 0), pitch = (n0 + 5) * cell;
    p.tmp = size_t(tiles * pitch);
    p.repeat = {ax.back()};
    s.jobs = n0;
    s.scratch = scratch + up64(size_t(slab));
    s.name += "] to tiles";
    s.run = [=](int64_t b, int64_t e, const uint8_t* in, uint8_t*, uint8_t* tmp, uint8_t* sc) {
      uint8_t* mine = sc + scratch;
      for (int64_t j = b; j < e; j++) {
        // The stages compute addresses in the output for slab j; this puts slab j into private memory.
        uint8_t* out = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(mine) - uintptr_t(j * os));
        for (const Stage& x : inner) x.run(j * (x.jobs / n0), (j + 1) * (x.jobs / n0), in, out, tmp, sc);
        for (int64_t t = 0; t < full; t++) {
          const float* from = reinterpret_cast<const float*>(mine + t * cell);
          float* to = reinterpret_cast<float*>(tmp + t * pitch + j * cell);
          for (int i = 0; i < 32; i += 8) _mm256_stream_ps(to + i, _mm256_load_ps(from + i));
        }
        if (rest) memcpy(tmp + full * pitch + j * cell, mine + full * cell, size_t(rest));
      }
      store_fence();
    };
    p.stages.push_back(std::move(s));

    ColOptions o;
    o.dbl = dbl; o.inverse = inverse; o.in_stride = cell; o.out_stride = os; o.nt = true;
    o.radices = choose_col(n0, dbl, measure);
    p.cols.push_back(std::make_unique<Col>(p.blob, n0, o));
    const Col *main = p.cols.back().get(), *tail = main;
    if (rest) { o.lanes = int(rest / cx); p.cols.push_back(std::make_unique<Col>(p.blob, n0, o)); tail = p.cols.back().get(); }
    Stage c;
    c.jobs = tiles;
    c.scratch = main->tmp_bytes();
    c.ns = double(slab / cx) * line_ns(n0, dbl);
    c.name = "tiles " + std::to_string(n0) + " (";
    for (size_t i = 0; i < o.radices.size(); i++) c.name += (i ? "x" : "") + std::to_string(o.radices[i]);
    c.name += ")";
    c.run = [=](int64_t b, int64_t e, const uint8_t*, uint8_t* out, uint8_t* tmp, uint8_t* sc) {
      for (int64_t t = b; t < e; t++) (t < full ? main : tail)->run(tmp + t * pitch, out + t * cell, sc);
      store_fence();
    };
    p.stages.push_back(std::move(c));
    return true;
  }

  // Large contiguous rank-1 transforms in two trips through memory.
  bool big(const std::vector<LoopDim>& ax, bool r2c, bool c2r, int64_t ie, int64_t oe) {
    const int64_t cx = dbl ? 16 : 8, W = 128 / cx, n = d.n[0];
    const bool real = r2c || c2r;
    if (portable || ax[0].is != ie || ax[0].os != oe || (real && n % 2)) return false;
    const int64_t h = real ? n / 2 : n, bytes = h * cx;
    if (!smooth(h) || h % W) return false;
    const bool many = d.batch >= int64_t(slots) && bytes <= (int64_t(4) << 20);  // then a thread per transform is better
    if (many || bytes < (slots > 1 ? (1 << 16) : (1 << 19))) return false;
    BigOptions o;
    const BigChoice c = choose_big(h, dbl, measure);
    if (c.a.empty()) return false;
    o.a = c.a; o.b = c.b;
    o.dbl = dbl; o.inverse = inverse;
    o.nt_tmp = o.nt_out = bytes >= (int64_t(8) << 20);
    p.bigs.push_back(std::make_unique<Big>(p.blob, h, o));
    const bool fence = o.nt_out;
    const Big* g = p.bigs.back().get();
    const RealStep* st = nullptr;
    if (real) { p.steps.push_back(std::make_unique<RealStep>(p.blob, h, dbl, c2r)); st = p.steps.back().get(); }
    const size_t spectrum = c2r ? up64(size_t(h + 1) * size_t(cx)) : 0;
    p.tmp = g->tmp_bytes() + spectrum;
    p.repeat = {ax[1]};
    auto text = [](const std::vector<int>& v) { std::string s; for (int r : v) s += (s.empty() ? "" : "x") + std::to_string(r); return s; };
    if (c2r) {
      Stage s;
      s.jobs = st->blocks(); s.ns = double(h) * 0.3;
      s.name = "real step";
      s.run = [=](int64_t b, int64_t e, const uint8_t* in, uint8_t*, uint8_t* tmp, uint8_t*) { st->run(b, e, in, tmp + g->tmp_bytes()); };
      p.stages.push_back(std::move(s));
    }
    Stage a;
    a.jobs = g->tiles_a(); a.ns = line_ns(h, dbl) / 2; a.scratch = g->buf_bytes();
    a.name = "big " + std::to_string(h) + " (" + text(o.a) + " | " + text(o.b) + ")";
    a.run = [=](int64_t b, int64_t e, const uint8_t* in, uint8_t*, uint8_t* tmp, uint8_t* sc) { g->run_a(b, e, c2r ? tmp + g->tmp_bytes() : in, tmp, sc); if (fence) store_fence(); };
    p.stages.push_back(std::move(a));
    Stage b2;
    b2.jobs = g->tiles_b(); b2.ns = line_ns(h, dbl) / 2; b2.scratch = g->buf_bytes();
    b2.name = "phase b";
    b2.run = [=](int64_t b, int64_t e, const uint8_t*, uint8_t* out, uint8_t* tmp, uint8_t* sc) { g->run_b(b, e, tmp, out, sc); if (fence) store_fence(); };
    p.stages.push_back(std::move(b2));
    if (r2c) {
      Stage s;
      s.jobs = st->blocks(); s.ns = double(h) * 0.3;
      s.name = "real step";
      s.run = [=](int64_t b, int64_t e, const uint8_t*, uint8_t* out, uint8_t*, uint8_t*) { st->run(b, e, out, out); };
      p.stages.push_back(std::move(s));
      wrap_h_ = h * cx;
    }
    return true;
  }

 public:
  int64_t wrap_h_ = 0;                                  // > 0: copy output element 0 to that offset before the last stage
};

}  // namespace

struct Plan {
  Desc d;
  uint32_t flags = 0;
  mutable std::once_flag once[2];
  mutable std::unique_ptr<Program> dir[2];
  mutable int64_t wrap[2] = {0, 0};
  size_t tmp = 0;
  std::string text;
  // cuFFT's rule for contiguous real transforms: in place, every row of the real side has room for n/2 + 1 complex numbers. That is another plan, made when
  // it is first needed.
  bool natural = false;
  mutable std::once_flag padded_once;
  mutable std::unique_ptr<Plan> padded;

  const Program* get(bool inverse) const {
    const int i = inverse ? 1 : 0;
    std::call_once(once[i], [&] {
      auto p = std::make_unique<Program>();
      Builder b(*p, d, flags, inverse);
      b.build();
      for (size_t k = 0; k + 1 < p->stages.size();) {
        Stage s;
        if (fuse(p->stages[k], p->stages[k + 1], b.slots, &s)) { p->stages[k] = std::move(s); p->stages.erase(p->stages.begin() + int(k) + 1); } else k++;
      }
      if (p->finish()) { wrap[i] = b.wrap_h_; dir[i] = std::move(p); }
    });
    return dir[i].get();
  }
};

static Desc padded_desc(const Desc& d) {
  Desc q = d;
  const uint32_t last = d.rank - 1;
  int64_t* st = is_r2c(d.type) ? q.istride : q.ostride;
  int64_t s = 1;
  for (uint32_t a = d.rank; a-- > 0;) { st[a] = s; s *= a == last ? 2 * (d.n[a] / 2 + 1) : d.n[a]; }
  int64_t& dist = is_r2c(d.type) ? q.idist : q.odist;
  dist = std::max(dist, s);                             // a larger distance was asked for: keep it
  return q;
}

void span_bytes(const Plan* p, bool in_place, size_t* in, size_t* out) {
  const Desc d = in_place && p->natural ? padded_desc(p->d) : p->d;
  int64_t a = (d.batch - 1) * d.idist, b = (d.batch - 1) * d.odist;
  for (uint32_t i = 0; i < d.rank; i++) {
    const bool last = i == d.rank - 1;
    a += ((last && is_c2r(d.type) ? d.n[i] / 2 + 1 : d.n[i]) - 1) * d.istride[i];
    b += ((last && is_r2c(d.type) ? d.n[i] / 2 + 1 : d.n[i]) - 1) * d.ostride[i];
  }
  const size_t elt = is_dbl(d.type) ? 8 : 4;
  *in = size_t(a + 1) * elt * (is_r2c(d.type) ? 1 : 2);
  *out = size_t(b + 1) * elt * (is_c2r(d.type) ? 1 : 2);
}

gwResult plan(Plan** out, const Desc& d, uint32_t flags) {
  if (!out) return GW_ERROR_INVALID_VALUE;
  *out = nullptr;
  if (d.rank < 1 || d.rank > 3 || d.batch < 1 || uint8_t(d.type) > uint8_t(Type::Z2D)) return GW_ERROR_INVALID_VALUE;
  double total = double(d.batch);
  for (uint32_t a = 0; a < d.rank; a++) {
    if (d.n[a] < 1 || d.istride[a] < 1 || d.ostride[a] < 1) return GW_ERROR_INVALID_VALUE;
    total *= double(d.n[a]);
  }
  if (total > 1e12 || (d.batch > 1 && (d.idist < 1 || d.odist < 1))) return GW_ERROR_INVALID_VALUE;
  auto p = std::make_unique<Plan>();
  p->d = d;
  p->flags = flags;
  const Program* g = p->get(is_c2r(d.type));
  if (!g) return GW_ERROR_OUT_OF_MEMORY;
  p->tmp = up64(g->tmp);
  p->text = g->text;
  *out = p.release();
  return GW_OK;
}

gwResult plan_many(Plan** out, uint32_t rank, const int64_t* n, const int64_t* inembed, int64_t istride, int64_t idist, const int64_t* onembed, int64_t ostride,
                   int64_t odist, Type type, int64_t batch, uint32_t flags, bool keep_strides) {
  if (!out || !n || rank < 1 || rank > 3) return GW_ERROR_INVALID_VALUE;
  Desc d;
  d.type = type; d.rank = rank; d.batch = batch;
  for (uint32_t a = 0; a < rank; a++) d.n[a] = n[a];
  auto side = [&](const int64_t* embed, int64_t stride, int64_t dist, bool halved, int64_t* st, int64_t* ds) {
    const bool natural = !embed && !keep_strides;
    int64_t s = natural ? 1 : stride;
    for (uint32_t a = rank; a-- > 0;) {
      st[a] = s;
      s *= embed ? embed[a] : (a == rank - 1 && halved) ? n[a] / 2 + 1 : n[a];
    }
    *ds = natural ? s : dist;
    if (batch == 1 && *ds < 1) *ds = s;
  };
  side(inembed, istride, idist, is_c2r(type), d.istride, &d.idist);
  side(onembed, ostride, odist, is_r2c(type), d.ostride, &d.odist);
  const gwResult r = plan(out, d, flags);
  const bool unit = !keep_strides || (istride == 1 && ostride == 1);
  if (r == GW_OK && !inembed && !onembed && unit && (is_r2c(type) || is_c2r(type)) && (rank > 1 || batch > 1)) (*out)->natural = true;
  return r;
}

void destroy(Plan* p) { delete p; }
size_t scratch_bytes(const Plan* p) { return p && p->tmp ? p->tmp + 64 : 0; }
const char* describe(const Plan* p) { return p ? p->text.c_str() : ""; }

gwResult exec(const Plan* p, const void* in, void* out, bool inverse, void* scratch, size_t scratch_size, bool serial) {
  if (!p || !in || !out) return GW_ERROR_INVALID_VALUE;
  if (in == out && p->natural) {
    std::call_once(p->padded_once, [&] { Plan* q = nullptr; if (plan(&q, padded_desc(p->d), p->flags) == GW_OK) p->padded.reset(q); });
    if (!(p = p->padded.get())) return GW_ERROR_OUT_OF_MEMORY;
    if (scratch_bytes(p) > scratch_size) { scratch = nullptr; scratch_size = 0; }
  }
  if (is_r2c(p->d.type)) inverse = false;
  if (is_c2r(p->d.type)) inverse = true;
  const Program* g = p->get(inverse);
  if (!g) return GW_ERROR_OUT_OF_MEMORY;
  const int64_t wrap = p->wrap[inverse ? 1 : 0];

  size_t per_slot = 0;
  for (const Stage& s : g->stages) per_slot = std::max(per_slot, s.scratch);
  per_slot = up64(per_slot) + 64;
  rt::ScratchLease lease;
  uint8_t* tmp = static_cast<uint8_t*>(scratch);
  const bool nested = rt::in_region();
  if (g->tmp && !tmp) {
    if (nested) return GW_ERROR_INVALID_VALUE;          // leases are not allowed inside regions
    lease = rt::ScratchLease(g->tmp + 64);
    if (!(tmp = static_cast<uint8_t*>(lease.data()))) return GW_ERROR_OUT_OF_MEMORY;
  } else if (g->tmp && up64(reinterpret_cast<uintptr_t>(tmp)) - reinterpret_cast<uintptr_t>(tmp) + g->tmp > scratch_size) return GW_ERROR_INVALID_VALUE;
  tmp = reinterpret_cast<uint8_t*>(up64(reinterpret_cast<uintptr_t>(tmp)));

  struct Job { const Stage* s; const uint8_t* in; uint8_t *out, *tmp; int64_t chunk; };
  auto body = [](void* c, uint32_t b, uint32_t e, uint32_t slot) {
    const Job& j = *static_cast<Job*>(c);
    uint8_t* sc = reinterpret_cast<uint8_t*>(up64(reinterpret_cast<uintptr_t>(rt::worker_ctx(slot).scratch)));
    j.s->run(int64_t(b) * j.chunk, std::min(int64_t(e) * j.chunk, j.s->jobs), j.in, j.out, j.tmp, sc);
  };
  auto run_all = [&](bool alone, uint32_t slot) {
    int64_t reps = 1;
    for (const LoopDim& r : g->repeat) reps *= r.n;
    for (int64_t rep = 0; rep < reps; rep++) {
      const uint8_t* x = static_cast<const uint8_t*>(in);
      uint8_t* y = static_cast<uint8_t*>(out);
      if (!g->repeat.empty()) { x += rep * g->repeat[0].is; y += rep * g->repeat[0].os; }
      for (size_t i = 0; i < g->stages.size(); i++) {
        const Stage& s = g->stages[i];
        if (wrap && i + 1 == g->stages.size()) memcpy(y + wrap, y, is_dbl(p->d.type) ? 16 : 8);
        if (alone) { s.run(0, s.jobs, x, y, tmp, reinterpret_cast<uint8_t*>(up64(reinterpret_cast<uintptr_t>(rt::worker_ctx(slot).scratch)))); continue; }
        Job j{&s, x, y, tmp, 1};
        const int64_t want = std::min<int64_t>(s.jobs, 16 * int64_t(rt::num_slots()));  // enough chunks for stealing to even things out
        j.chunk = (s.jobs + want - 1) / want;
        const uint32_t chunks = uint32_t((s.jobs + j.chunk - 1) / j.chunk);
        if (s.ns < rt::parallel_threshold_ns() || chunks == 1) rt::run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t sl) {
          const Job& q = *static_cast<Job*>(c);
          q.s->run(0, q.s->jobs, q.in, q.out, q.tmp, reinterpret_cast<uint8_t*>(up64(reinterpret_cast<uintptr_t>(rt::worker_ctx(sl).scratch))));
        }, &j);
        else rt::parallel_for(chunks, 1, body, &j);
      }
    }
  };
  if (nested) {
    const uint32_t slot = rt::current_slot();
    if (rt::worker_ctx(slot).scratch_cap < per_slot) return GW_ERROR_INVALID_VALUE;
    run_all(true, slot);
    return GW_OK;
  }
  rt::Lead lead;
  if (gwResult r = rt::reserve_worker_memory(0, 0, per_slot); r != GW_OK) return r;
  if (serial || (p->flags & kSerial)) run_all(true, lead.slot()); else run_all(false, 0);
  return GW_OK;
}

}  // namespace gw::fft
