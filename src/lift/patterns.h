// patterns.h - what the matchers share. Private to lift.
//
// A matcher sees normalised stores, never instructions: "for all points of a box, the cell at this affine address becomes this expression". It either recognises
// an algorithm and fills a Plan, or says that this is not its pattern (returns false), or refuses with a reason (throws Refusal).
#pragma once
#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "lift/evaluate.h"
#include "runtime/pool.h"

namespace gw::lift {

[[noreturn]] inline void refuse(const std::string& why) { throw Refusal(why); }

// ---- plans ------------------------------------------------------------------------------------------------------------------------------------

// The pointers of one launch.
struct Pointers {
  const uint64_t* slots;
  char* operator()(int slot) const { return reinterpret_cast<char*>(slots[slot]); }
};
struct Access {
  int slot;
  int64_t lo, hi;                      // bytes relative to the pointer
  bool write;
  int align;
};
struct Plan {
  std::string kind, detail;
  uint32_t used_contract = 0;          // GW_CONTRACT_* bits without which the plan would not be allowed; 0: every bit equals the kernel's
  double est_ns = 0;                   // expected time of run()
  std::vector<Access> accesses;        // everything that run() may touch
  bool repeatable = false;             // see LiftedPlan
  std::function<rt::Fault(const Pointers&)> run;
};
// What a matcher may use and has to respect.
struct Terms {
  uint32_t contract = 0;               // allowed relaxations
  uint32_t mxcsr = 0x1F80;             // the mode the kernel runs in
  bool allow(uint32_t bit) const { return (contract & bit) != 0; }
  bool flushes() const { return (mxcsr & 0x8040) != 0; }
};

// ---- normal form of one effect ----------------------------------------------------------------------------------------------------------------

struct Axis {                          // one dimension of the box: 0 <= counter < extent
  int counter;
  int64_t extent;
};
struct Store {
  Effect::Kind kind;
  int base, slot;                      // symbol of the buffer, and the number of its pointer slot
  Poly addr;                           // byte offset inside the buffer
  Ty ty;
  E val;
  std::vector<Axis> dims;
  std::vector<E> guards;               // conditions that could not be turned into bounds
  StepOp op;                           // of an Atomic
  int seq;
};
struct LoadRef {
  int base, slot;
  Poly addr;
  Ty ty;
};
// Clips the thread ranges by the guard, splits ids that are used as id / N and id % N, and lets every axis start at 0.
Store normalise(const Summary& s, const Effect& e);
// The proof that nobody notices the order: no thread reads a cell that another thread or an earlier store writes, and no two stores hit one cell (unless they are
// atomics of one kind). Drops stores that a later one overwrites, and lists all accesses with bounds.
std::vector<Access> check_memory(std::vector<Store>& stores);

// ---- queries ----------------------------------------------------------------------------------------------------------------------------------

bool depends_on(E e, int s);
int64_t stride(const Poly& p, int s);                              // coefficient of s; throws if p is not affine in s
bool linear(const Poly& p, const std::vector<int>& only);          // affine, and free of all other symbols
LoadRef load_ref(E e);
E sole(E e);                                                       // the expression behind an integer that is just one atom, else e
E detach(E e);                                                     // steps behind the last loop become plain operations: c = sum; c += bias  ->  sum + bias
std::vector<E> folds_in(E e);                                      // outermost accumulations and recurrences
int64_t constant_value(const Poly& p);
std::vector<int> counters_of(const std::vector<Axis>& d);
struct Factors {                                                   // one accumulation step c += +-a * b
  E a, b;
  bool fused, negated;
};
std::optional<Factors> product_of(const Step& n);
struct Nest {                                                      // for l0 { for l1 { .. body } }
  std::vector<std::pair<int, Poly>> loops;
  std::vector<Step> body;
};
Nest flatten(const std::vector<Step>& v);

using Env = std::map<int, int64_t>;                                // symbol -> value
inline int64_t volume(const std::vector<Axis>& d) {
  int64_t n = 1;
  for (const Axis& a : d) n *= a.extent;
  return n;
}

// The points of a box, numbered with the last axis fastest. Used inside regions: only the constructor allocates.
inline constexpr size_t kMostAxes = 16;                            // every box has fewer axes than this
struct Points {
  std::vector<int64_t> extents;
  explicit Points(const std::vector<Axis>& d) {
    if (d.size() >= kMostAxes) refuse("too many dimensions");
    for (const Axis& a : d) extents.push_back(a.extent);
  }
  void values(int64_t index, int64_t* v) const {                   // v[i] = value of counter i
    for (size_t i = extents.size(); i-- > 0; index /= extents[i]) v[i] = index % extents[i];
  }
};
// Where an address moves to from point to point of a box, in bytes, without its constant term.
struct Offsets {
  std::vector<std::pair<int64_t, int64_t>> steps;                  // extent and stride
  Offsets(const Poly& addr, const std::vector<Axis>& d) {
    for (const Axis& a : d) steps.push_back({a.extent, stride(addr, a.counter)});
  }
  int64_t at(int64_t index) const {
    int64_t sum = 0;
    for (size_t i = steps.size(); i-- > 0; index /= steps[i].first) sum += index % steps[i].first * steps[i].second;
    return sum;
  }
};

// Exact evaluation of integer expressions for concrete symbol values. Throws if the expression touches memory.
class IntEval {
 public:
  Env env;
  std::map<E, int64_t> given;                                      // values of loads, or of any other expression
  int64_t of(const Poly& p);
  int64_t value(E e);
  bool truth(E e);

 private:
  int64_t symbol_value(int s);
};

// ---- parallel execution -----------------------------------------------------------------------------------------------------------------------

// f(chunk, slot) for all chunks, in the given floating-point mode. Guest memory may only be touched in here. f may be abandoned at any memory access, so it must
// not own anything that needs a destructor.
template <class F>
rt::Fault parallel(int64_t chunks, uint32_t mxcsr, F&& f) {
  if (chunks <= 0) return rt::kNoFault;
  const auto body = [](void* context, uint32_t begin, uint32_t end, uint32_t slot) {
    F& call = *static_cast<std::remove_reference_t<F>*>(context);
    for (uint32_t c = begin; c < end; c++) call(int64_t(c), slot);
  };
  rt::RegionOptions options;
  options.mxcsr = mxcsr;
  void* context = const_cast<void*>(static_cast<const void*>(&f));
  return chunks == 1 ? rt::run_inline(1, body, context, options) : rt::parallel_for(uint32_t(chunks), 1, body, context, options);
}
// [0, n) in `chunks` pieces that are multiples of `unit`: the bounds of piece c.
struct Piece { int64_t begin, end; };
inline Piece piece(int64_t n, int64_t unit, int64_t chunks, int64_t c) {
  const int64_t units = (n + unit - 1) / unit;
  return {std::min(n, units * c / chunks * unit), std::min(n, units * (c + 1) / chunks * unit)};
}
// Number of chunks for work that takes `ns` on one core: 1 if a fork does not pay, else a few per slot.
int64_t chunks_for(double ns, int64_t most);
// Expected wall time of work that takes `ns` on one core.
double shared_ns(double ns);

// The right to open regions, kept across several of them, together with memory for every slot. Hold one while using anything that belongs to the plan and
// changes, such as Program::Run: host threads that run one plan at the same time then take turns. Not inside regions.
class Workspace {
 public:
  explicit Workspace(size_t bytes_per_slot = 0) { ok_ = !bytes_per_slot || rt::reserve_worker_memory(0, 0, bytes_per_slot) == GW_OK; }
  bool ok() const { return ok_; }                                  // else return out_of_memory()
  template <class T = char> T* of(uint32_t slot) const { return reinterpret_cast<T*>(rt::worker_ctx(slot).scratch); }  // 64-byte aligned

 private:
  rt::Lead lead_;
  bool ok_;
};
constexpr rt::Fault out_of_memory() { return rt::fault_trap(GW_ERROR_OUT_OF_MEMORY); }

// ---- the matchers -----------------------------------------------------------------------------------------------------------------------------

// Each takes a group of stores that must be produced together, and may rewrite it.
using Matcher = bool (*)(std::vector<Store>& stores, const Terms& terms, Plan& plan);
bool match_gemm(std::vector<Store>&, const Terms&, Plan&);
bool match_scan(std::vector<Store>&, const Terms&, Plan&);
bool match_histogram(std::vector<Store>&, const Terms&, Plan&);
bool match_reduction(std::vector<Store>&, const Terms&, Plan&);
bool match_transpose(std::vector<Store>&, const Terms&, Plan&);
bool match_window(std::vector<Store>&, const Terms&, Plan&);
bool match_dft(std::vector<Store>&, const Terms&, Plan&);
bool match_nbody(std::vector<Store>&, const Terms&, Plan&);

// normal form -> memory proof -> matchers. Stores that do not belong together are matched separately. Throws Refusal. The summary's context must be current.
Plan match(const Summary& summary, const Terms& terms);

}  // namespace gw::lift
