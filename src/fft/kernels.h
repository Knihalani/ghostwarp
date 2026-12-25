// kernels.h - generated FFT kernels: a contiguous transform (Row) and a transform down the columns of a matrix, one vector of columns at a time (Col).
// Private to src/fft.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "fft/codelet.h"

namespace gw::fft {

// Code, constants and twiddle tables of one plan. Everything is added first, then commit() maps it (code read-only and executable).
class Blob {
 public:
  Blob() = default;
  ~Blob();
  Blob(const Blob&) = delete;
  Blob& operator=(const Blob&) = delete;
  size_t add_code(const std::vector<uint8_t>& c);
  std::vector<uint8_t>& table(size_t* at);              // the buffer to append to; *at = 64-byte aligned offset of the next byte
  size_t add_table(const std::vector<uint8_t>& t) { size_t at; auto& v = table(&at); v.insert(v.end(), t.begin(), t.end()); return at; }
  bool commit();
  const uint8_t* code_at(size_t off) const { return code_map_ + off; }
  const uint8_t* table_at(size_t off) const { return data_map_ + off; }
  size_t bytes() const { return code_bytes_ + data_bytes_; }

 private:
  std::vector<uint8_t> code_, tables_;
  uint8_t *code_map_ = nullptr, *data_map_ = nullptr;
  size_t code_bytes_ = 0, data_bytes_ = 0;
};

// cos and sin of 2 pi m / n, rounded from extended precision.
class Roots {
 public:
  explicit Roots(int64_t n);
  void get(int64_t m, long double* c, long double* s) const;

 private:
  int64_t n_, step_;
  std::vector<long double> hi_, lo_;                    // cos, sin pairs of multiples of step_ and of 1
};

// Appends one row of a table of vectors: every slot for lanes K = first + shuf_lane(l), theta_j = 2 pi j K / n.
void append_vector_slots(std::vector<uint8_t>& t, const std::vector<Slot>& slots, const Roots& rt, int64_t n, bool dbl, int64_t first);

struct Kern {
  Pass desc;
  EmitStats stats;
  std::vector<Slot> slots;
  size_t code_off = 0, tw_off = 0, cst_off = 0;
  int64_t outer = 1;                                    // iterations of the outermost loop
  int64_t outer_in = 0, outer_out = 0, outer_tw = 0;    // bytes from one of them to the next
  PassFn fn = nullptr;
  const uint8_t *tw = nullptr, *cst = nullptr;
  void resolve(const Blob& b);
  // Iterations [b, e) of the outermost loop.
  void run(const uint8_t* in, uint8_t* out, int64_t b, int64_t e) const {
    if (b < e) fn(in + b * outer_in, out + b * outer_out, tw + b * outer_tw, cst, e - b, e == outer || desc.loops.size() > 1);
  }
};

struct RowOptions { bool dbl = false, inverse = false; std::vector<int> radices; bool nt = false; int prefetch = 0; };
// nt: also make a last pass with non-temporal stores. prefetch: 1 = first pass, 2 = the others; pays when the data does not fit into the L1 cache. +4: twiddle
// tables 16 times smaller for a few more operations (Tw::Mixed); pays when tables and data compete for the cache.

// n-point transform of contiguous interleaved data. in == out is allowed: all data goes through tmp.
class Row {
 public:
  Row(Blob& b, int64_t n, const RowOptions& o);
  void resolve(const Blob& b) { for (Kern& k : k_) k.resolve(b); if (nt_.desc.nt) nt_.resolve(b); }
  size_t tmp_bytes() const { return tmp_bytes_; }
  int passes() const { return int(k_.size()); }
  const Kern& kern(int p) const { return k_[size_t(p)]; }
  int64_t outer(int p) const { return p == 0 ? blocks0_ : k_[size_t(p)].outer; }
  // Part [b, e) of pass p, which has outer(p) independent parts.
  void run_pass(int p, int64_t b, int64_t e, const uint8_t* in, uint8_t* out, uint8_t* tmp) const {
    const Kern& k = k_[size_t(p)];
    if (p == 0) {
      uint8_t* dst = k_.size() == 1 ? out : tmp;
      if (tail0_ && e == blocks0_) { k.fn(in + tail0_in_, dst + tail0_out_, k.tw, k.cst, 1, 0); e--; }
      k.run(in, dst, b, e);
    } else k.run(tmp, p + 1 == passes() ? out : tmp, b, e);
  }
  // stream: write the result past the caches, if there is a kernel for it and out is aligned.
  void run(const uint8_t* in, uint8_t* out, uint8_t* tmp, bool stream = false) const {
    const bool aligned = (reinterpret_cast<uintptr_t>(out) & 63) == 0;
    if (stream && aligned && nt_.desc.nt) {
      for (int p = 0; p + 1 < passes(); p++) run_pass(p, 0, outer(p), in, out, tmp);
      nt_.run(tmp, out, 0, nt_.outer);
      return;
    }
    // The last of two passes maps blocks of the intermediate array onto the same blocks of the result, so that array can be the output: one array less in the cache.
    if (direct_ && aligned && in != out) tmp = out;
    for (int p = 0; p < passes(); p++) run_pass(p, 0, outer(p), in, out, tmp);
  }

 private:
  std::vector<Kern> k_;
  Kern nt_;
  bool direct_ = false;
  size_t tmp_bytes_ = 0;
  int64_t blocks0_ = 1, tail0_in_ = 0, tail0_out_ = 0;
  bool tail0_ = false;                                  // the last block of pass 0 overlaps the one before it
};

struct ColOptions { bool dbl = false, inverse = false; std::vector<int> radices; int64_t in_stride = 0, out_stride = 0; int lanes = 0; bool prefetch = false, nt = false; };
// Strides in bytes. lanes 0 = full. prefetch: the next group of columns, for matrices larger than the cache. nt: a last pass with non-temporal stores is used when
// the output is 64-byte aligned (full lanes and more than one pass only).

// m-point transforms of `lanes` neighbouring columns of interleaved data, rows in_stride / out_stride bytes apart.
class Col {
 public:
  Col(Blob& b, int64_t m, const ColOptions& o);
  void resolve(const Blob& b) { for (Kern& k : k_) k.resolve(b); if (nt_.desc.nt) nt_.resolve(b); }
  size_t tmp_bytes() const { return tmp_bytes_; }
  int passes() const { return int(k_.size()); }
  const Kern& kern(int p) const { return k_[size_t(p)]; }
  void run(const uint8_t* in, uint8_t* out, uint8_t* tmp) const {
    const int np = passes();
    const bool stream = nt_.desc.nt && (reinterpret_cast<uintptr_t>(out) & 63) == 0;
    for (int p = 0; p < np; p++) { const Kern& k = p + 1 == np && stream ? nt_ : k_[size_t(p)]; k.run(p == 0 ? in : tmp, p + 1 == np ? out : tmp, 0, k.outer); }
  }

 private:
  std::vector<Kern> k_;
  Kern nt_;
  size_t tmp_bytes_ = 0;
};

enum class Kind : uint8_t { Complex, RealToHalf, HalfToReal };
// How to compute many short transforms: Lanes = one transform per lane; Short = one or two at a time, completely in registers (Pass::radix2); Lines = one by one.
enum class Batch : uint8_t { Lanes, Short, Lines };
struct StackOptions { bool dbl = false, inverse = false; Kind kind = Kind::Complex; int64_t in_dist = 0, out_dist = 0; bool prefetch = false; Batch how = Batch::Lanes; bool nt = false; };
// Distances: bytes between transforms. nt: with Batch::Short, also make a kernel with non-temporal stores.

// Short transforms, a vector of them at a time, each contiguous. Up to 64 points: one codelet that transposes, transforms and transposes back in registers. Longer
// complex ones: the same steps through a buffer. in == out is allowed if every transform overwrites itself.
class Stack {
 public:
  Stack(Blob& b, int64_t n, const StackOptions& o);
  static bool possible(int64_t n, bool dbl, Kind kind);         // Batch::Lanes
  static bool possible_short(int64_t n, bool dbl);              // Batch::Short, complex only
  int64_t width() const { return width_; }                      // transforms per group
  void resolve(const Blob& b) { for (Kern& k : k_) k.resolve(b); if (nt_.desc.nt) nt_.resolve(b); }
  size_t tmp_bytes() const { return tmp_bytes_; }
  bool can_stream() const { return nt_.desc.nt; }
  // stream: write around the caches if there is a kernel for it and out is aligned; the caller issues the store fence.
  void run(const uint8_t* in, uint8_t* out, int64_t groups, uint8_t* tmp, bool stream = false) const {
    if (k_.size() == 1) {
      const Kern& k = stream && nt_.desc.nt && (reinterpret_cast<uintptr_t>(out) & 63) == 0 ? nt_ : k_[0];
      k.fn(in, out, k.tw, k.cst, groups, 0);
      return;
    }
    for (int64_t g = 0; g < groups; g++, in += group_in_, out += group_out_) {
      k_[0].run(in, tmp, 0, k_[0].outer);
      k_[1].run(tmp, tmp, 0, k_[1].outer);
      k_[2].run(tmp, tmp, 0, k_[2].outer);
      k_[3].run(tmp, out, 0, k_[3].outer);
    }
  }
  const std::vector<Kern>& kerns() const { return k_; }

 private:
  std::vector<Kern> k_;
  Kern nt_;
  size_t tmp_bytes_ = 0;
  int64_t group_in_ = 0, group_out_ = 0, width_ = 0;
};

// One transform of a length for which possible_short() holds: the same code, half of the lanes unused if the group is two.
class Short {
 public:
  Short(Blob& b, int64_t n, bool dbl, bool inverse);
  void resolve(const Blob& b) { k_.resolve(b); }
  void run(const uint8_t* in, uint8_t* out) const { k_.fn(in, out, k_.tw, k_.cst, 1, 0); }

 private:
  Kern k_;
};

struct BigOptions { bool dbl = false, inverse = false; std::vector<int> a, b; bool nt_tmp = false, nt_out = false; };

// One large contiguous transform, n = n1 n2 with n1 = prod(a), n2 = prod(b), in two trips through memory. Phase A transforms the n2 columns of an n1 x n2 matrix, 16
// neighbouring columns (one tile) at a time inside the cache, and leaves lanes running over the first output digit. Phase B transforms along n2, one vector of
// output indices k1 (one tile) at a time, twiddles included, and writes X[k1 + n1 k2]. Needs a[0] % lanes == 0 and n2 >= lanes. tmp: tmp_bytes() shared by all
// threads; buf: buf_bytes() per thread. in == out is allowed.
class Big {
 public:
  Big(Blob& b, int64_t n, const BigOptions& o);
  void resolve(const Blob& b) { for (Kern& k : a_) k.resolve(b); for (Kern& k : b_) k.resolve(b); for (Kern& k : bnt_) k.resolve(b); }
  size_t tmp_bytes() const { return size_t(rows_ * pitch_); }
  size_t buf_bytes() const { return buf_bytes_; }
  int64_t tiles_a() const { return tiles_a_; }
  int64_t tiles_b() const { return rows_; }
  void run_a(int64_t b, int64_t e, const uint8_t* in, uint8_t* tmp, uint8_t* buf) const;
  void run_b(int64_t b, int64_t e, const uint8_t* tmp, uint8_t* out, uint8_t* buf) const;
  // On one thread; work: tmp_bytes() + buf_bytes().
  void run(const uint8_t* in, uint8_t* out, uint8_t* work) const { run_a(0, tiles_a_, in, work, work + tmp_bytes()); run_b(0, rows_, work, out, work + tmp_bytes()); }
  const std::vector<Kern>& kerns_a() const { return a_; }
  const std::vector<Kern>& kerns_b() const { return b_; }

 private:
  std::vector<Kern> a_, b_, bnt_;                       // bnt_: phase B with a last pass that uses non-temporal stores, for 64-byte aligned output
  int64_t n1_, n2_, rows_, pitch_, tiles_a_, cx_;
  size_t buf_bytes_ = 0;
};

// Radix sequences worth trying for n, best estimate first. row: contiguous transform (first radix fills vectors), else column transform.
std::vector<std::vector<int>> radix_plans(int64_t n, bool dbl, bool row, size_t max);
double plan_cost(int64_t n, bool dbl);                 // estimated cost of the best contiguous plan, arbitrary unit; infinite if there is none
bool smooth(int64_t n);                                 // only factors 2 3 5 7 11 13
int vector_lanes(bool dbl);

}  // namespace gw::fft
