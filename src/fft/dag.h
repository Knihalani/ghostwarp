// dag.h - straight-line vector code as a graph: algebra on top, scheduling and register allocation below. Private to src/fft.
//
// A codelet is built as a graph of real vector operations (one node = one vector of lanes). Building applies the algebra that matters for FFTs:
//   - negation is a flag on edges and disappears into add/sub/fma forms;
//   - a complex value carries a deferred real scale factor (cosine). It is multiplied in by the next addition, as the free multiplier of an FMA, so that
//     a rotation costs two operations instead of four ("ratio form": c*(x - t*y) with t = tan);
//   - the scale can be symbolic: the cosine of an external twiddle. Ratios of such scales are entries of the twiddle table, computed at plan time.
//
// emit() orders the graph with the cache-oblivious scheduler of FFTW's genfft (cut the graph into an input half and an output half, recurse into connected
// components), then allocates registers with Belady's rule (evict the value whose next use is farthest away), folding loads into instructions where that saves a
// register.
#pragma once
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

#include "fft/asm.h"

namespace gw::fft {

// Value of one twiddle-table column, theta_j = 2 pi j k / N for leg j (leg -1: cos = 1).
enum class SlotKind : uint8_t { Ratio, Tan, Cos, Sin };  // num * cos(theta_a) / cos(theta_b); tan(theta_a); cos(theta_a); sin(theta_a)
struct Slot {
  SlotKind kind = SlotKind::Ratio;
  double num = 1;
  int a = -1, b = -1;
  bool operator<(const Slot& o) const {
    if (kind != o.kind) return kind < o.kind;
    if (a != o.a) return a < o.a;
    if (b != o.b) return b < o.b;
    return num < o.num;
  }
};

struct V { int id = -1; bool neg = false; };  // id -1 = zero
inline V operator-(V v) { return {v.id, v.id >= 0 && !v.neg}; }


enum class Op : uint8_t {
  Load, TwSlot, Const, ConstVec,                        // leaves: re-loadable from memory
  Add, Sub, Mul, Fma, Fnma, Fms,                        // a+b, a-b, a*b, c+a*b, c-a*b, a*b-c
  Fmaddsub, Fmsubadd,                                   // even lanes a*b-c, odd lanes a*b+c; and the reverse
  ShufP, UnpckLo, UnpckHi, Unpck64Lo, Unpck64Hi, Shuf128, PermIn128, PermT2, PermV,
  Neg,                                                  // xor with the sign bit
  Insert128,                                            // a (or nothing, if a < 0) with 128 bits from memory in lane imm
  Store, StoreLane128, StoreHalf256, StoreNt,
};

struct Node {
  Op op;
  int a = -1, b = -1, c = -1;
  int imm = 0;          // shuffle control, lane number, or mask register of a masked store
  int area = 0;         // Load/Store: 0 or 1, which of two moving pointers
  double val = 0;       // Const
  int32_t disp = 0;     // Load/Store: address; TwSlot: slot number; ConstVec: index into vecs
};

struct EmitStats { int arith = 0, shuffles = 0, stores = 0, loads = 0, spills = 0, reloads = 0, moves = 0; };

class Dag {
 public:
  Dag(bool dbl, int lanes) : dbl(dbl), lanes(lanes) {}
  bool dbl;
  int lanes;
  std::vector<Node> n;
  std::vector<Slot> slots;                              // in table order, valid after emit()
  std::vector<std::vector<int64_t>> vecs;               // bit patterns, one element per lane

  V load(int32_t disp, int mask = 0, int area = 0);              // mask: lanes outside k-register `mask` read as zero and are not touched
  V insert128(V a, int32_t disp, int lane, int area = 0); // read exactly once, where the graph says so
  V constant(double v);
  V slot(const Slot& s);
  V constvec(const std::vector<double>& x);             // one value per lane
  V indexvec(const std::vector<int64_t>& idx);
  V add(V a, V b);
  V sub(V a, V b) { return add(a, -b); }
  V mul(V a, V b);
  V fma(V c, V a, V b);                                 // c + a*b
  V fmaddsub(V a, V b, V c, bool subadd);               // needs positive a*b
  V shuf(Op op, V a, V b, int imm = 0);
  V perm2(V a, V b, V idx);                             // lanes of the pair (a, b)
  V pos(V a);                                           // materialise a negation
  void store(Op op, V v, int32_t disp, int imm = 0, int area = 0);

  // Code for the graph. Registers: base address of each area; in_place: the outputs overwrite the inputs, so an input
  // may not be read twice.
  struct Bases { Gpr in[2], out[2], tw, cst, stack; int32_t in_bias = 0, out_bias = 0, tw_bias = 0; bool tw_bcast = false; };
  struct Prefetch { Mem at; int hint; };
  // Constants are appended to `pool` (deduplicated there), whose start is at the cst base.
  // `prefetch` is spread evenly over the instructions, so that the transfers run while the arithmetic does.
  EmitStats emit(Asm& as, const Bases& b, bool in_place, std::vector<uint8_t>& pool, int* stack_bytes, const std::vector<Prefetch>& prefetch = {});
  int count_arith() const;

 private:
  struct Hash { size_t operator()(const Node& x) const; };
  struct Same { bool operator()(const Node& x, const Node& y) const; };
  std::unordered_map<Node, int, Hash, Same> memo_;      // value numbering
  std::map<Slot, int> slot_ids_;
  std::vector<Slot> raw_slots_;
  std::vector<int> stores_;
  V node(const Node& x);
  V twin(const Node& x, const Node& negated);           // x, or minus the node that already computes -x
  std::vector<int> schedule();
};

}  // namespace gw::fft
