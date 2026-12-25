// codelet.h - DFT algebra on a Dag, and the pass descriptions the planner hands to the emitter. Private to src/fft.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fft/dag.h"

namespace gw::fft {

struct Sc { double num = 1; int sym = -1; };            // scale: num * cos(theta_sym)
struct Cx { V re, im; Sc s; };

// Butterfly algebra.
class Algebra {
 public:
  explicit Algebra(Dag& g) : d(g), slot([&g](const Slot& s) { return g.slot(s); }) {}
  Dag& d;
  // x[j] -> X[k] = sum x[j] exp(-2 pi i jk/n). All outputs carry the scale of x[0].
  std::vector<Cx> dft(const std::vector<Cx>& x);
  Cx rotate(Cx x, int p, int q);                        // times exp(-2 pi i p/q)
  Cx twiddle(Cx x, int leg);                            // times exp(-i theta_leg), theta from the twiddle table
  V ratio(Sc num, Sc den);                              // multiplier num/den; id -1 with neg=false means 1
  V madd(V c, V x, Sc num, Sc den, double k = 1);       // c + k*(num/den)*x
  std::function<V(const Slot&)> slot;                   // where twiddle values come from; default: the table
 private:
  std::vector<Cx> pow2(const std::vector<Cx>& x);
  std::vector<Cx> prime(const std::vector<Cx>& x);
};

// Rows..: lane t belongs to another transform, whose interleaved data starts t * stride bytes further on. RowsReal: real numbers; RowsHalf: radix/2 + 1 complex
// numbers, the rest following from the symmetry of a real transform.
enum class In : uint8_t { Interleaved, Split, Rows, RowsReal, RowsHalf };
enum class Out : uint8_t { Interleaved, Split, SplitTransposed, Rows, RowsReal, RowsHalf };
// Twiddle factors w^(j K) of leg j, by where K comes from: a table row of vectors, K different in every lane; a table row of numbers, K the same in all lanes; or
// K = K0 + lane, the K0 part from a table row of numbers and the lane part from constants (two multiplications, but a table 16 times smaller).
enum class Tw : uint8_t { None, Vector, Broadcast, Mixed };

// One pass: nested loops around one codelet. Addresses in bytes. The count of the outermost loop is an argument of the generated function, so that a pass can be cut
// into pieces for several threads.
struct Loop { int64_t count = 1; int64_t in_step = 0, out_step = 0, tw_rows = 0; };  // tw_rows: in rows of the twiddle table, whose width follows from the codelet
struct Pass {
  int radix = 1;
  int radix2 = 0;                                       // != 0: complete transforms of radix * radix2 contiguous points in registers, see short_group()
  In in = In::Split;
  Out out = Out::Split;
  Tw tw = Tw::None;
  int64_t tw_n = 0;                                     // Mixed: w = exp(-2 pi i / tw_n)
  int64_t in_stride = 0, out_stride = 0;                // between legs. SplitTransposed: out_stride is the distance between rows (lanes)
  int64_t out_block = 0;                                // SplitTransposed: distance between blocks of `lanes` elements of a row; 0 = adjacent
  bool identity = false;                                // no transform, only the change of layout from `in` to `out`
  bool swap_in = false, swap_out = false;               // exchange re and im (inverse transform)
  std::vector<Loop> loops;                              // innermost first, at most three; the count of the last one is ignored
  int in_lanes = 0;                                     // > 0: only that many lanes exist in the input (Interleaved); 0 = all
  int out_lanes = 0;                                    // > 0: only that many lanes are stored (Interleaved) ...
  bool out_lanes_last_only = false;                     // ... but only in the last iteration of the innermost loop, if the `tail` argument is 1
  bool in_place = false;                                // the outputs overwrite the inputs
  bool nt = false;                                      // non-temporal stores
  int64_t prefetch_in = 0, prefetch_out = 0;            // != 0: prefetch the lines that far ahead of every leg (for reading / for writing)
  int prefetch_hint = 1;                                // 1 = t0, 2 = t1
};
// Transforms per iteration of a pass with radix2, so that vectors are full in both steps; 0 if the combination is not possible. in_stride and out_stride are the
// distances between these transforms; with 0 for both there is only one of them (and part of the lanes does nothing).
int short_group(bool dbl, int lanes, int r1, int r2);

struct PassCode {
  std::vector<uint8_t> code;
  std::vector<Slot> slots;                              // the columns of the twiddle table: vectors with Tw::Vector, else numbers
  EmitStats stats;
  std::vector<uint8_t> pool;                            // constants
};
// Generated function. tw, cst: 64-byte aligned (cst: a copy of the constants). The code can be moved.
using PassFn = void (*)(const void* in, void* out, const void* tw, const void* cst, int64_t count, int64_t tail);
PassCode emit_pass(bool dbl, int lanes, const Pass& p);
// The same, remembering recent results: directions, repeated plans and timed candidates share most of their passes.
std::shared_ptr<const PassCode> cached_pass(bool dbl, int lanes, const Pass& p);

// The step between a complex transform of h points and a real one of n = 2h points, in blocks of `lanes` pairs (k, h-k), k ascending from 0:
//   real-to-complex: X[k] from Z, where Z[h] must have been set to Z[0];  complex-to-real (c2r): Z[k] from X, unnormalised.
// Arguments of the generated function: in, out point at element 0; dist = byte distance from the ascending to the descending block, initially (h - lanes + 1)
// elements; count blocks. in == out is allowed. last = 1 if the last of these blocks is block real_blocks(h) - 1: it stores only what is left in the middle.
int64_t real_blocks(int64_t h, int lanes);
using RealFn = void (*)(const void* in, void* out, const void* tw, const void* cst, int64_t count, int64_t dist, int64_t last);
PassCode emit_real_pass(bool dbl, int lanes, bool c2r, int64_t h);

// y[i] = x[i] * w[i] for interleaved complex numbers, count blocks of kProductBlock bytes. w is stored as pairs of vectors (every real part twice, every imaginary
// part twice), see product_table. x == y is allowed. Reads and writes whole blocks; w 64-byte aligned.
constexpr int kProductBlock = 256;
using ProductFn = void (*)(const void* x, void* y, const void* w, int64_t count);
std::vector<uint8_t> emit_product(bool dbl);

// Lane order of vectors in Split buffers: position p of the vector holds element shuf_lane(p) of its block of `lanes` elements.
int shuf_lane(int lanes, bool dbl, int p);

}  // namespace gw::fft
