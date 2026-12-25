// machine.h - the abstract machine of the interpreter. Private to src/interp.
//
// A kernel is decoded once per call of run_blocks() into Steps. A thread runs on a frame: an array of 64-bit slots that holds the
// registers of the function, its constants and its special registers alike, so that every operand of a Step is simply a slot number.
// A slot holds the bits of the value, sign- or zero-extended; readers look at as many low bits as their type has.
//
// There is one handler per operation and type. Handlers never see barriers and warp operations through: they park the thread, and the scheduler
// (machine.cpp) completes the operation for the whole group.
#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "interp/interp.h"
#include "mathlib/mathlib.h"
#include "ptx/kernel_view.h"
#include "ptx/link.h"
#include "ptx/math_names.h"

namespace gw::interp {

struct CallSite;
struct FunctionCode;
struct Step;
struct Thread;
class Machine;

using Handler = void (*)(Thread&, const Step&);

struct Step {
  Handler run = nullptr;
  uint32_t guard = 0;                // slot of the predicate; the step is skipped if it equals skip_if
  uint32_t dest = 0, dest2 = 0;      // slots
  uint32_t src[5] = {};              // slots of the operands behind the destination, in the order written
  uint8_t skip_if = 0;
  uint8_t mode = 0;                  // a rounding mode, a comparison, ...: up to the handler
  uint8_t flags = 0;                 // kFlush, ...
  uint8_t count = 0;                 // number of operands
  // Memory: address = slot[base] + extend(slot[index] * scale + displacement)
  enum class Wrap : uint8_t { None, Zero32, Sign32 } wrap = Wrap::None;  // how a 32-bit offset is extended
  uint32_t base = 0, index = 0, scale = 1;
  int64_t displacement = 0;
  uint32_t target = 0;               // of a branch, an index into FunctionCode::steps
  const std::vector<uint32_t>* table = nullptr;  // of brx.idx, also step indices
  const CallSite* call = nullptr;
  const mathlib::FunctionInfo* math = nullptr;   // the approximation behind sin, lg2, ...
  const ptx::Inst* inst = nullptr;
};
enum : uint8_t { kFlush = 1, kSaturate = 2, kRelu = 4, kNaN = 8, kAbs = 16, kXorSign = 32 };  // Step::flags of arithmetic
inline constexpr int kCombineShift = 4;  // comparisons: a ptx::Combine sits in the upper half of the flags

// Where the caller keeps an argument or wants a result, and where the callee expects or leaves it.
struct Place {
  bool is_memory = false;            // slot[slot] is the address, or the value sits in the slot itself
  uint32_t slot = 0;
  uint32_t offset = 0, size = 0;
};

struct CallSite {
  std::vector<Place> args, rets;     // in the frame of the caller
  const FunctionCode* callee = nullptr;                       // direct
  std::unordered_map<uint64_t, const FunctionCode*> targets;  // indirect: token -> function
  uint32_t token = 0;                                         // indirect: the slot of the token
  ptx::Builtin builtin = ptx::Builtin::None;
  std::string name;                                           // of a built-in or undefined function
  ptx::MathSignature signature;                               // Builtin::Math
  const mathlib::FunctionInfo* math = nullptr;
};

struct FunctionCode {
  const ptx::Function* function = nullptr;
  std::vector<Step> steps;
  std::vector<uint64_t> initial;     // the slots of a new frame, before specials and addresses are filled in
  struct SpecialSlot { uint32_t slot; ptx::Special special; };
  std::vector<SpecialSlot> specials; // registers that do not change while a thread lives
  struct AddressSlot { uint32_t slot; int64_t offset; };
  std::vector<AddressSlot> addresses;  // addresses of private variables: private memory of the frame + offset
  uint32_t private_bytes = 0;
  std::vector<Place> args, rets;     // in the own frame
};

struct Program {
  const ptx::KernelView* view = nullptr;
  std::vector<std::unique_ptr<FunctionCode>> functions;  // [0] is the kernel
  std::vector<std::unique_ptr<CallSite>> calls;
  std::vector<std::unique_ptr<std::vector<uint32_t>>> tables;
};

// Decodes all functions the kernel reaches. Throws ptx::KernelError. Instructions that are not supported only fail when they are executed.
void decode(const ptx::KernelView& view, const Resolve& resolve, const GwLaunch& launch, const WorkerCtx& ctx, Program* out);

// The handler of an instruction that only computes; null if there is none. Sets the fields of the step that the handler wants besides operands.
Handler integer_handler(const ptx::Inst& inst, Step* s);
Handler float_handler(const ptx::Inst& inst, Step* s);
Handler memory_handler(const ptx::Inst& inst, Step* s);
Handler video_handler();

// Finishes set and setp: combines the result with a predicate and writes it in the form the instruction wants.
void store_comparison(Thread& t, const Step& s, bool holds);

// Building blocks for the decoder.
Handler copy_handler(ptx::Type t);   // slot[src[0]] to slot[dest]
Handler memory_address_handler();    // the address of a memory operand as a value
Handler insert_handler();            // `scale` bytes of slot[src[0]] to byte `displacement` of the 16 bytes at slot[dest]
Handler extract_handler();           // the other way round
uint64_t float_literal(uint64_t bits, bool is_f32, ptx::Type to);  // an f32 or f64 literal used as an operand of type `to`

// ---- threads ----

struct Frame {                       // in private memory, followed by the slots and the private variables
  Frame* caller;
  const Step* call;                  // the calling step; execution goes on behind it
  const FunctionCode* code;
  char* memory;                      // private variables
};

struct Thread {
  enum class State : uint8_t { Ready, Yielded, Waiting, Finished };

  uint64_t* r = nullptr;             // the slots of the current frame
  const Step* pc = nullptr;          // the next step
  State state = State::Ready;
  bool carry = false;                // CC.CF
  uint32_t slice = 0;                // backward branches left before others get their turn
  uint32_t depth = 0;                // of calls
  uint32_t index = 0;                // in the block
  const Step* waiting = nullptr;     // the barrier or warp operation it is parked at
  Frame* frame = nullptr;
  char* top = nullptr;               // of the used private memory
  char* limit = nullptr;
  Machine* machine = nullptr;

  template <class T> T get(uint32_t slot) const {
    T v;
    std::memcpy(&v, &r[slot], sizeof v);
    return v;
  }
  template <class T> void set(uint32_t slot, T v) {
    if constexpr (std::is_integral_v<T> && sizeof(T) < 8) {
      r[slot] = uint64_t(int64_t(v));  // extends according to the signedness of T
    } else {
      if constexpr (sizeof(T) < 8) r[slot] = 0;
      std::memcpy(&r[slot], &v, sizeof v);
    }
  }
};

// The slot of a predicate holds 0 or 1.
template <> inline bool Thread::get<bool>(uint32_t slot) const { return r[slot] & 1; }
template <> inline void Thread::set<bool>(uint32_t slot, bool v) { r[slot] = v; }

[[noreturn]] void fail(const Thread& t, const Step& s, gwResult code, const std::string& what);  // names the instruction and the thread

// Control flow, calls and everything that parks a thread.
void step_unsupported(Thread& t, const Step& s);
void step_nothing(Thread& t, const Step& s);
void step_branch(Thread& t, const Step& s);
void step_branch_table(Thread& t, const Step& s);
void step_call(Thread& t, const Step& s);
void step_return(Thread& t, const Step& s);
void step_exit(Thread& t, const Step& s);
void step_trap(Thread& t, const Step& s);
void step_park(Thread& t, const Step& s);
void step_special(Thread& t, const Step& s);        // clocks: they change while a thread runs
void step_stack_save(Thread& t, const Step& s);
void step_stack_restore(Thread& t, const Step& s);
void step_alloca(Thread& t, const Step& s);
void step_is_shared(Thread& t, const Step& s);
void step_is_local(Thread& t, const Step& s);
void step_is_global(Thread& t, const Step& s);

// Turns a function into a handler: operands are read with the types of its parameters, the result goes to the destination.
template <auto F> struct Pure;
template <class R, class... A, R (*F)(A...)> struct Pure<F> {
  static void run(Thread& t, const Step& s) { apply(t, s, std::index_sequence_for<A...>{}); }

 private:
  template <size_t... I> static void apply(Thread& t, const Step& s, std::index_sequence<I...>) { t.set<R>(s.dest, F(t.get<A>(s.src[I])...)); }
};
template <auto F> inline constexpr Handler pure = &Pure<F>::run;

// ---- the machine ----

class Machine {
 public:
  ~Machine();
  // Runs blocks [begin, end). Returns the number of steps.
  uint64_t run(const Program& program, const GwLaunch& launch, WorkerCtx& ctx, uint64_t begin, uint64_t end);

  uint64_t special(const Thread& t, const ptx::Special& s) const;
  void enter(Thread& t, const FunctionCode& f, const Step* call);
  bool is_private(uint64_t address) const { return address - uint64_t(memory_) < memory_bytes_; }
  bool is_shared(uint64_t address) const { return address - uint64_t(ctx_->shared) < shared_bytes_; }
  const GwLaunch& launch() const { return *launch_; }
  std::string position(const Thread& t) const;  // "block: [0,0,0], thread: [1,0,0]"

 private:
  static constexpr uint32_t kWarp = 32;
  void reserve(uint32_t threads, size_t entry_bytes);
  void start(uint64_t block);
  void run_block(uint64_t block);
  void run_thread(Thread& t);
  bool release_warp(uint32_t warp, bool impatient);
  bool release_barrier();
  void complete(uint32_t warp, uint32_t lanes);
  void release(Thread& t);
  uint32_t lanes_waiting_like(uint32_t warp, uint32_t lane, bool same_step) const;

  const Program* program_ = nullptr;
  const GwLaunch* launch_ = nullptr;
  WorkerCtx* ctx_ = nullptr;
  std::vector<Thread> threads_;
  uint32_t block_[3] = {};           // position of the current block
  size_t shared_bytes_ = 0;
  uint64_t steps_ = 0;
  char* memory_ = nullptr;           // private memory of all threads, reserved but only touched where used
  size_t memory_bytes_ = 0, thread_bytes_ = 0;
};

}  // namespace gw::interp
