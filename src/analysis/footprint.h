// footprint.h - which bytes a launch touches, known before it runs. FROZEN CONTRACT. Module: analysis. No LLVM.
//
// Three stages:
//   Footprint          symbolic, extracted once per kernel, stored in the disk cache
//   FootprintPlan      bound to one shape: everything that depends only on grid and block is folded. One per jit::LaunchPlan
//   ConcreteFootprint  evaluated for one launch: what the planner reasons about
// All are conservative: `known` false means "could be anything", an access that is not `exact` may touch less than it says, never more.
//
// Roots. Every address is rooted at a pointer slot of the kernel (base/kernel_info.h) or at a module variable, and stays inside the allocation the root points
// into, as C requires. An address that is rooted at neither (a pointer loaded from memory) makes the whole footprint unknown.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "base/types.h"

namespace gw::analysis {

// Integer expression over launch symbols, evaluated in 64-bit two's complement. Symbols of a kernel with n slots: 0..n-1 are the slots
// (narrow ones zero-extended; use SExt), n + s are the launch symbols below.
enum LaunchSymbol : int { kTid = 0, kCtaid = 3, kNtid = 6, kNctaid = 9, kGid = 12, kDynShared = 15, kLaunchSymbols = 16 };  // three axes each

// Trees are for analysis and pattern matching. Nothing walks them per launch: bind() turns them into flat linear forms.
struct Expr {
  enum Kind : uint8_t { Const, Sym, Add, Mul, Loop /* {start, step, trips-1}: covers all iterations */, SExt, ZExt, Trunc, SMax, SMin, UMax, UMin, UDiv, SDiv, Unknown };
  Kind kind = Unknown;
  uint8_t bits = 64;                 // casts: the narrow width. Sym: width of the slot
  int64_t c = 0;                     // Const: value. Sym: index
  std::vector<Expr> s;               // operands
  static Expr constant(int64_t v) { Expr e; e.kind = Const; e.c = v; return e; }
  static Expr symbol(int index, uint8_t bits = 64) { Expr e; e.kind = Sym; e.c = index; e.bits = bits; return e; }
};

// Launch symbol values: the slots followed by kLaunchSymbols entries.
struct SymbolValues { std::vector<uint64_t> v; int nslots = 0; };
SymbolValues symbols_for(const KernelInfo& k, const GwLaunch& launch, std::span<const Range> globals);

struct Interval { int64_t lo = 0, hi = 0; bool ok = false; };  // inclusive
// Range of e while each launch symbol s in `varying` (bit s of the mask) runs over [0, extent) of its axis. ok = false: unbounded or Unknown.
Interval range_of(const Expr& e, const SymbolValues& sym, uint32_t varying);
bool has_unknown(const Expr& e);

enum class Mode : uint8_t { Read = 1, Write = 2, Atomic = 4 };  // Atomic counts as a write that commutes with itself iff Access::commutes

struct Access {
  int32_t slot = -1;                 // the root is this slot, or, if negative,
  int32_t global = -1;               // the module variable KernelInfo::globals[global]. Exactly one of the two is >= 0
  Mode mode = Mode::Read;
  uint8_t op = 0;                    // Atomic: atomicrmw opcode + 1; accesses with equal op commute
  bool commutes = false;             // Atomic whose old value is unused, on integers, or fp min/max
  uint32_t width = 4;                // bytes per access
  Expr offset;                       // byte offset from the root; may contain Loop nodes
  Expr guard;                        // over symbols: the access happens only when guard >= 0; Unknown = maybe, Const 0 = always
};
struct Footprint {
  bool known = false;                // every global access is listed (each may still have an Unknown offset, which touches its whole allocation).
                                     // Loads of Const slots are not listed: evaluation adds them to the reads by itself
  std::vector<Access> accesses;
};

// Everything in which two launches of one FootprintPlan can differ.
struct LaunchValues {
  const uint64_t* slots = nullptr;   // one per KernelInfo::slots, see load_slots()
  std::span<const Range> globals;    // storage of KernelInfo::globals, see jit::Kernel::global_ranges()
  Dim3 grid;                         // the launch's own grid
};

// Immutable, thread-safe, free of addresses. Defined in footprint.cpp.
struct FootprintPlan;
// Components of `grid` that are 0 are not fixed: they are read from LaunchValues::grid. cost: KernelSummary::cost.
std::shared_ptr<const FootprintPlan> bind(const Footprint& f, const Expr& cost, const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared);

// One access of one launch. The bytes touched by the thread with ids (tid, ctaid) are
//     [base + sum tid_stride[a]*tid[a] + sum block_stride[a]*ctaid[a] + extra.lo,  ... + extra.hi)
// for the threads inside `guard`, given in global ids. extra covers the width and all sequential loops of the thread.
struct ConcreteAccess {
  uintptr_t base = 0;
  int64_t tid_stride[3] = {0, 0, 0}, block_stride[3] = {0, 0, 0};
  int64_t extra_lo = 0, extra_hi = 0;
  Box3 guard;
  Range hull;                        // everything this access can touch in the launch, clipped to the allocation of the root
  int32_t slot = -1, global = -1;    // the root, as in Access
  Mode mode = Mode::Read;
  uint8_t op = 0;
  bool commutes = false;
  bool affine = false;               // the formula above holds; otherwise only `hull` is meaningful
  bool gid_affine = false;           // block_stride[a] == tid_stride[a] * block[a]: address depends on the global id only
  bool exact = false;                // affine, and every thread inside guard really performs it on exactly these bytes (dense)
  // Same bytes for the same thread as `o`: base, strides, extra and guard all equal.
  bool same_as(const ConcreteAccess& o) const;
};
struct ConcreteFootprint {
  bool known = false;                // false: assume the launch reads and writes all device memory
  bool order_free = false;           // proven: no thread touches bytes another thread writes, except commuting atomics. Threads may then be
                                     // reordered, split and interleaved with other launches at will. Always false for may_spin kernels
  std::vector<ConcreteAccess> accesses;
  std::vector<Range> reads, writes;  // merged hulls, sorted. reads includes the bytes of the Const slots
};

// Finds the allocation containing an address, {0,0} if none (rt::arena_range in the engine, a lambda in tests).
//
// Roots that are in no known allocation are legal: pointers from plain malloc, and end pointers (`k(x + n)`, indexing backwards), because the arena leaves a
// gap after every allocation. The rules, for all functions below:
//   1. If the root is in no allocation, root - 1 is tried: end pointers belong to the allocation they end.
//   2. If that fails too, an access with a computable hull keeps it, unclipped, and an access with an Unknown offset makes the footprint unknown.
//   3. Clipping never empties the hull of an access whose guard admits a thread: the hull is then kept unclipped. A dependence must never get lost.
using FindAllocation = Range (*)(uintptr_t);

// Target: 100 ns for a typical kernel, so that windows of a thousand launches are affordable. Allocates only inside *out, which may be reused.
void concretise(const FootprintPlan& p, const LaunchValues& v, FindAllocation find, ConcreteFootprint* out);
// Only the merged ranges the launch may write, for Ledger::note_write on the direct path. Target: 20 ns. Returns their number, or -1 if the footprint is
// unknown or more than `capacity` ranges would be needed.
int write_hulls(const FootprintPlan& p, const LaunchValues& v, FindAllocation find, Range* out, uint32_t capacity);
// KernelSummary::cost summed over all threads of the launch; NaN if unknown. A few ns.
double launch_cost(const FootprintPlan& p, const LaunchValues& v);
// bind() + load_slots() + concretise() for callers that do this once: tests, tools, lift.
void concretise_once(const Footprint& f, const KernelInfo& k, const GwLaunch& launch, std::span<const Range> globals, FindAllocation find, ConcreteFootprint* out);

// May the two launches touch a common byte with at least one write (commuting atomics of the same op excepted)?
bool conflict(const ConcreteFootprint& a, const ConcreteFootprint& b);

// Flat encoding for the disk cache. decode advances *p and returns false on malformed input.
void encode(const Footprint& f, std::vector<int64_t>* out);
bool decode(const int64_t** p, const int64_t* end, Footprint* out);
void encode(const Expr& e, std::vector<int64_t>* out);
bool decode(const int64_t** p, const int64_t* end, Expr* out);

}  // namespace gw::analysis
