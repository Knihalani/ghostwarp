// Execution: threads, calls, barriers, warp operations.
#include "interp/machine.h"

#include <sys/mman.h>

#include <algorithm>
#include <bit>

namespace gw::interp {

using ptx::Inst;
using ptx::KernelError;
using ptx::Mod;
using ptx::Op;
using ptx::SpecialKind;
using ptx::Type;
using State = Thread::State;

namespace {

constexpr size_t kFrameAlign = 128;  // the largest alignment PTX allows for a variable
constexpr size_t kStackBytes = 512 << 10;  // per thread, for calls, private arrays and alloca. A GPU has 512 KB at most
constexpr uint32_t kSlice = 1024;    // backward branches and calls before the other threads of the block get a turn
// Rounds of nothing but loop iterations before an unsynchronised warp operation goes ahead without the lanes that are still running. They may be waiting for one
// of the parked lanes, which a GPU would not hold up. But they may also just compute for long, and then they are missed: about 10^9 iterations it is.
constexpr int kPatience = 1 << 20;

size_t frame_bytes(const FunctionCode& f) {
  return ptx::align_up(ptx::align_up(sizeof(Frame) + 8 * f.initial.size(), kFrameAlign) + f.private_bytes, kFrameAlign);
}

char* bytes_at(uint64_t* r, const Place& p) {
  return p.is_memory ? reinterpret_cast<char*>(r[p.slot] + p.offset) : reinterpret_cast<char*>(&r[p.slot]);
}

void copy_place(uint64_t* from_slots, const Place& from, uint64_t* to_slots, const Place& to) {
  if (!to.is_memory) to_slots[to.slot] = 0;
  std::memmove(bytes_at(to_slots, to), bytes_at(from_slots, from), std::min(from.size, to.size));
}

}  // namespace

void fail(const Thread& t, const Step& s, gwResult code, const std::string& what) {
  std::string message;
  if (s.inst && s.inst->line) message = "line " + std::to_string(s.inst->line) + ": " + std::string(s.inst->text) + ": ";
  throw KernelError(code, message + what + " (" + t.machine->position(t) + ")");
}

// ---- control flow ----

void step_unsupported(Thread& t, const Step& s) { fail(t, s, GW_ERROR_NOT_SUPPORTED, "not supported"); }
void step_nothing(Thread&, const Step&) {}

static void jump(Thread& t, const Step& s, uint32_t target) {
  const Step* const to = &t.frame->code->steps[target];
  if (to <= &s && --t.slice == 0) t.state = State::Yielded;
  t.pc = to;
}
void step_branch(Thread& t, const Step& s) { jump(t, s, s.target); }
void step_branch_table(Thread& t, const Step& s) {
  const uint32_t i = t.get<uint32_t>(s.src[0]);
  if (i >= s.table->size()) fail(t, s, GW_ERROR_LAUNCH_FAILURE, "branch index " + std::to_string(i) + " is out of range");
  jump(t, s, (*s.table)[i]);
}
void step_exit(Thread& t, const Step&) { t.state = State::Finished; }
void step_trap(Thread& t, const Step& s) { fail(t, s, GW_ERROR_LAUNCH_FAILURE, "trap"); }
void step_park(Thread& t, const Step& s) {
  t.state = State::Waiting;
  t.waiting = &s;
}

void step_special(Thread& t, const Step& s) {
  switch (SpecialKind(s.mode)) {
    case SpecialKind::Clock: t.set<uint32_t>(s.dest, uint32_t(gw_rt_clock64())); break;
    case SpecialKind::ClockHi: t.set<uint32_t>(s.dest, uint32_t(gw_rt_clock64() >> 32)); break;
    case SpecialKind::Clock64: t.set<uint64_t>(s.dest, gw_rt_clock64()); break;
    case SpecialKind::GlobalTimerLo: t.set<uint32_t>(s.dest, uint32_t(gw_rt_globaltimer())); break;
    case SpecialKind::GlobalTimerHi: t.set<uint32_t>(s.dest, uint32_t(gw_rt_globaltimer() >> 32)); break;
    default: t.set<uint64_t>(s.dest, gw_rt_globaltimer()); break;
  }
}

void step_is_shared(Thread& t, const Step& s) { t.set<bool>(s.dest, t.machine->is_shared(t.get<uint64_t>(s.src[0]))); }
void step_is_local(Thread& t, const Step& s) { t.set<bool>(s.dest, t.machine->is_private(t.get<uint64_t>(s.src[0]))); }
void step_is_global(Thread& t, const Step& s) {
  const uint64_t a = t.get<uint64_t>(s.src[0]);
  t.set<bool>(s.dest, !t.machine->is_shared(a) && !t.machine->is_private(a));
}

// ---- stack ----

void step_stack_save(Thread& t, const Step& s) { t.set<uint64_t>(s.dest, uint64_t(t.top)); }
void step_stack_restore(Thread& t, const Step& s) {
  char* const p = reinterpret_cast<char*>(t.get<uint64_t>(s.src[0]));
  if (p < t.frame->memory || p > t.top) fail(t, s, GW_ERROR_LAUNCH_FAILURE, "not a value of stacksave in this function");
  t.top = p;
}
void step_alloca(Thread& t, const Step& s) {
  const uint64_t size = s.inst->type == Type::U32 ? t.get<uint32_t>(s.src[0]) : t.get<uint64_t>(s.src[0]);
  const uint64_t align = s.count > 1 ? t.get<uint32_t>(s.src[1]) : 8;
  if (!std::has_single_bit(align)) fail(t, s, GW_ERROR_INVALID_PTX, "the alignment is not a power of two");
  const uint64_t start = ptx::align_up(uint64_t(t.top), align);
  if (size > uint64_t(t.limit) || start + size > uint64_t(t.limit)) fail(t, s, GW_ERROR_LAUNCH_FAILURE, "stack overflow");
  t.top = reinterpret_cast<char*>(start + size);
  t.set<uint64_t>(s.dest, start);
}

// ---- calls ----

void Machine::enter(Thread& t, const FunctionCode& f, const Step* call) {
  char* const start = reinterpret_cast<char*>(ptx::align_up(uint64_t(t.top), kFrameAlign));
  const size_t size = frame_bytes(f);
  if (start + size > t.limit) fail(t, *call, GW_ERROR_LAUNCH_FAILURE, "stack overflow in " + f.function->name);
  auto* const frame = reinterpret_cast<Frame*>(start);
  auto* const slots = reinterpret_cast<uint64_t*>(frame + 1);
  std::memcpy(slots, f.initial.data(), 8 * f.initial.size());
  frame->caller = t.frame, frame->call = call, frame->code = &f;
  frame->memory = start + size - ptx::align_up(f.private_bytes, kFrameAlign);
  for (const auto& s : f.specials) slots[s.slot] = special(t, s.special);
  for (const auto& a : f.addresses) slots[a.slot] = uint64_t(frame->memory) + uint64_t(a.offset);
  t.frame = frame, t.r = slots, t.top = start + size;
  t.pc = f.steps.data();
  t.depth++;
}

static void enter_function(Thread& t, const Step& s, const FunctionCode& f) {
  uint64_t* const caller = t.r;
  t.machine->enter(t, f, &s);
  for (size_t i = 0; i < f.args.size(); i++) copy_place(caller, s.call->args[i], t.r, f.args[i]);
  if (--t.slice == 0) t.state = State::Yielded;  // recursion is a loop too
}

void step_return(Thread& t, const Step&) {
  const Frame& f = *t.frame;
  if (!f.caller) { t.state = State::Finished; return; }
  uint64_t* const caller = reinterpret_cast<uint64_t*>(f.caller + 1);
  for (size_t i = 0; i < f.code->rets.size(); i++) copy_place(t.r, f.code->rets[i], caller, f.call->call->rets[i]);
  t.pc = f.call + 1;
  t.r = caller;
  t.top = reinterpret_cast<char*>(t.frame);
  t.frame = f.caller;
  t.depth--;
}

namespace {

template <class T> T argument(const Thread& t, const CallSite& c, size_t i) {
  T v;
  std::memcpy(&v, bytes_at(t.r, c.args[i]), sizeof v);
  return v;
}
template <class T> void set_result(Thread& t, const CallSite& c, T v) {
  if (!c.rets[0].is_memory) t.r[c.rets[0].slot] = 0;
  std::memcpy(bytes_at(t.r, c.rets[0]), &v, std::min<size_t>(sizeof v, c.rets[0].size));
}

void call_math(Thread& t, const Step& s, const CallSite& c) {
  if (!c.math) fail(t, s, GW_ERROR_NOT_SUPPORTED, "the math function " + c.name + " is not available");
  // Arguments and results are arrays of the type of the function. Integer arguments (ldexp) are passed as numbers too.
  alignas(16) char in[4 * 8], out[2 * 8];
  const bool is_f32 = c.math->ty != Ty::F64;
  const size_t n = c.signature.args.size(), size = is_f32 ? 4 : 8;
  if (n > 4) fail(t, s, GW_ERROR_NOT_SUPPORTED, "too many arguments");
  for (size_t i = 0; i < n; i++) std::memcpy(in + i * size, bytes_at(t.r, c.args[i]), size);
  mathlib::eval(*c.math, in, out);
  if (!c.signature.has_pair) {
    if (!c.rets[0].is_memory) t.r[c.rets[0].slot] = 0;
    std::memcpy(bytes_at(t.r, c.rets[0]), out, ptx::bytes(c.signature.result));  // llroundf returns more bytes than it takes
    return;
  }
  for (size_t i = 0; i < 2; i++) std::memcpy(argument<void*>(t, c, n + i), out + i * size, size);
}

[[noreturn]] void assertion(const Thread& t, const CallSite& c) {
  const auto text = [&](size_t i) { const char* p = argument<const char*>(t, c, i); return std::string(p ? p : "?"); };
  throw KernelError(GW_ERROR_ASSERT, text(1) + ":" + std::to_string(argument<uint32_t>(t, c, 2)) + ": " + text(3) + ": " + t.machine->position(t) +
                                         " Assertion `" + text(0) + "` failed.");
}

}  // namespace

void step_call(Thread& t, const Step& s) {
  const CallSite& c = *s.call;
  if (c.callee) return enter_function(t, s, *c.callee);
  if (c.name.empty()) {
    const auto f = c.targets.find(t.get<uint64_t>(c.token));
    if (f == c.targets.end()) fail(t, s, GW_ERROR_LAUNCH_FAILURE, "the pointer does not point to a function of this type");
    return enter_function(t, s, *f->second);
  }
  switch (c.builtin) {
    case ptx::Builtin::Vprintf: return set_result<int32_t>(t, c, gw_rt_vprintf(argument<const char*>(t, c, 0), argument<const void*>(t, c, 1)));
    case ptx::Builtin::Malloc:
      return set_result<void*>(t, c, gw_rt_malloc(c.args[0].size == 4 ? argument<uint32_t>(t, c, 0) : argument<uint64_t>(t, c, 0)));
    case ptx::Builtin::Free: return gw_rt_free(argument<void*>(t, c, 0));
    case ptx::Builtin::AssertFail: assertion(t, c);
    case ptx::Builtin::PureVirtual: fail(t, s, GW_ERROR_LAUNCH_FAILURE, "call of a pure virtual function");
    case ptx::Builtin::Math: return call_math(t, s, c);
    case ptx::Builtin::None: fail(t, s, GW_ERROR_NOT_SUPPORTED, "call of the undefined function " + c.name);
  }
}

// ---- threads ----

Machine::~Machine() {
  if (memory_) munmap(memory_, memory_bytes_);
}

void Machine::reserve(uint32_t threads, size_t entry_bytes) {
  const size_t each = ptx::align_up(entry_bytes + kStackBytes, 4096);
  if (each > thread_bytes_ || each * threads > memory_bytes_) {
    if (memory_) munmap(memory_, memory_bytes_);
    memory_ = nullptr, memory_bytes_ = 0, thread_bytes_ = 0;
    void* const p = mmap(nullptr, each * threads, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) throw KernelError(GW_ERROR_OUT_OF_MEMORY, "no address space for the private memory of a block");
    memory_ = static_cast<char*>(p), memory_bytes_ = each * threads, thread_bytes_ = each;
  }
  threads_.resize(threads);
}

uint64_t Machine::special(const Thread& t, const ptx::Special& s) const {
  const uint32_t* const size = launch_->block;
  const uint32_t lane = t.index % kWarp, bit = 1u << lane;
  switch (s.kind) {
    case SpecialKind::Tid:
      return s.axis == 0 ? t.index % size[0] : s.axis == 1 ? t.index / size[0] % size[1] : t.index / (size[0] * size[1]);
    case SpecialKind::Ntid: return size[s.axis];
    case SpecialKind::Ctaid: return block_[s.axis];
    case SpecialKind::Nctaid: return launch_->grid[s.axis];
    case SpecialKind::LaneId: return lane;
    case SpecialKind::WarpId: return t.index / kWarp;
    case SpecialKind::NWarpId: return (launch_->threads_per_block + kWarp - 1) / kWarp;
    case SpecialKind::GridId: return launch_->grid_id;
    case SpecialKind::LanemaskEq: return bit;
    case SpecialKind::LanemaskLt: return bit - 1;
    case SpecialKind::LanemaskLe: return bit | (bit - 1);
    case SpecialKind::LanemaskGe: return ~(bit - 1);
    case SpecialKind::LanemaskGt: return ~(bit | (bit - 1));
    case SpecialKind::TotalShared: return launch_->shared_bytes;
    case SpecialKind::DynamicShared: return launch_->shared_bytes - launch_->dynamic_shared;
    default: return s.value;
  }
}

std::string Machine::position(const Thread& t) const {
  const auto triple = [](uint64_t x, uint64_t y, uint64_t z) {
    return "[" + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) + "]";
  };
  const uint32_t x = launch_->block[0], y = launch_->block[1];
  return "block: " + triple(block_[0], block_[1], block_[2]) + ", thread: " + triple(t.index % x, t.index / x % y, t.index / (x * y));
}

void Machine::start(uint64_t block) {
  block_[0] = uint32_t(block % launch_->grid[0]);
  block_[1] = uint32_t(block / launch_->grid[0] % launch_->grid[1]);
  block_[2] = uint32_t(block / launch_->grid[0] / launch_->grid[1]);
  static const Step kLaunch;
  for (uint32_t i = 0; i < threads_.size(); i++) {
    Thread& t = threads_[i];
    t = Thread();
    t.machine = this;
    t.index = i;
    t.top = memory_ + i * thread_bytes_;
    t.limit = t.top + thread_bytes_;
    enter(t, *program_->functions[0], &kLaunch);
  }
}

void Machine::run_thread(Thread& t) {
  t.state = State::Ready;
  t.slice = kSlice;
  uint64_t steps = 0;
  while (t.state == State::Ready) {
    const Step& s = *t.pc++;
    steps++;
    if ((t.r[s.guard] & 1) != s.skip_if) s.run(t, s);
  }
  steps_ += steps;
}

// ---- scheduling ----
//
// A thread runs until it finishes, parks or has used up its slice. What parks at a barrier waits for all living threads of the block. What parks at a warp
// operation waits for the lanes it wants to talk to:
//   .sync forms   the living lanes of the member mask, at the same instruction. If they are parked elsewhere for good, the launch fails, as it would hang on a GPU;
//   other forms   as many lanes as can get there: until every other lane of the warp has parked elsewhere or finished. Of several groups the one that is
//                 furthest behind in the program goes first, so that diverged lanes meet again.

void Machine::release(Thread& t) {
  t.waiting = nullptr;
  t.state = State::Ready;
}

namespace {

bool waits_for_block(const Thread& t) { return t.state == State::Waiting && t.waiting->inst->op == Op::Bar; }
bool waits_for_warp(const Thread& t) { return t.state == State::Waiting && t.waiting->inst->op != Op::Bar; }

bool is_synchronised(const Step& s) { return s.inst->has(Mod::Sync); }
uint32_t member_mask(const Thread& t) { return is_synchronised(*t.waiting) ? t.get<uint32_t>(t.waiting->src[t.waiting->count - 1]) : ~0u; }

// The same operation, though maybe another copy of the instruction.
bool same_operation(const Inst& a, const Inst& b) {
  return a.op == b.op && a.type == b.type && a.ops.size() == b.ops.size() && a.mods.subset_of(b.mods) && b.mods.subset_of(a.mods);
}

template <class F> void for_each_lane(uint32_t lanes, F&& f) {
  for (; lanes; lanes &= lanes - 1) f(uint32_t(std::countr_zero(lanes)));
}

}  // namespace

// The lanes parked at the operation that `lane` waits at.
uint32_t Machine::lanes_waiting_like(uint32_t warp, uint32_t lane, bool same_step) const {
  const Thread* const t = &threads_[size_t(warp) * kWarp];
  const size_t n = std::min<size_t>(kWarp, threads_.size() - size_t(warp) * kWarp);
  const uint32_t mask = member_mask(t[lane]);
  uint32_t r = 0;
  for (uint32_t i = 0; i < n; i++) {
    if (!waits_for_warp(t[i]) || member_mask(t[i]) != mask) continue;
    const bool same = same_step ? t[i].waiting == t[lane].waiting : same_operation(*t[i].waiting->inst, *t[lane].waiting->inst);
    if (same) r |= 1u << i;
  }
  return r;
}

// Completes what can be completed in a warp. impatient: some lanes only spin, probably waiting for a parked one.
bool Machine::release_warp(uint32_t warp, bool impatient) {
  Thread* const t = &threads_[size_t(warp) * kWarp];
  const size_t n = std::min<size_t>(kWarp, threads_.size() - size_t(warp) * kWarp);
  uint32_t living = 0, parked = 0, running = 0;
  for (uint32_t i = 0; i < n; i++) {
    if (t[i].state == State::Finished) continue;
    living |= 1u << i;
    if (waits_for_warp(t[i])) parked |= 1u << i;
    else if (t[i].state != State::Waiting) running |= 1u << i;
  }
  if (!parked) return false;

  bool released = false;
  for (const bool same_step : {true, false}) {  // copies of an instruction only meet if nothing else helps
    if (!same_step && (released || running)) break;
    uint32_t left = parked;
    while (left) {
      const uint32_t lane = uint32_t(std::countr_zero(left));
      const uint32_t group = lanes_waiting_like(warp, lane, same_step);
      left &= ~group;
      if (!is_synchronised(*t[lane].waiting) || (member_mask(t[lane]) & living & ~group)) continue;
      complete(warp, group);
      parked &= ~group;
      released = true;
    }
  }
  if (released || !parked || (running && !impatient)) return released;

  // Unsynchronised forms: deepest call first, then the lowest address.
  uint32_t first = ~0u;
  for_each_lane(parked, [&](uint32_t i) {
    if (is_synchronised(*t[i].waiting)) return;
    if (first == ~0u || t[i].depth > t[first].depth || (t[i].depth == t[first].depth && t[i].waiting < t[first].waiting)) first = i;
  });
  if (first == ~0u) return false;
  complete(warp, lanes_waiting_like(warp, first, true));
  return true;
}

// Barriers do not have to be the same instruction in every thread: there is one barrier per block.
bool Machine::release_barrier() {
  uint32_t living = 0, waiting = 0, count = 0;
  bool all = true, any = false;
  for (const Thread& t : threads_) {
    if (t.state == State::Finished) continue;
    living++;
    if (!waits_for_block(t)) return false;
    waiting++;
    if (!t.waiting->inst->has(Mod::Reduce)) continue;
    const bool p = t.get<bool>(t.waiting->src[1]);
    count += p, all &= p, any |= p;
  }
  if (!waiting || waiting != living) return false;
  for (Thread& t : threads_) {
    if (t.state == State::Finished) continue;
    const Step& s = *t.waiting;
    if (s.inst->has(Mod::Reduce)) {
      if (s.inst->has(Mod::Popc)) t.set<uint32_t>(s.dest, count);
      else t.set<bool>(s.dest, s.inst->has(Mod::And) ? all : any);
    }
    release(t);
  }
  return true;
}

// ---- warp operations ----

namespace {

// The lane that a shfl reads, and whether it is in range.
struct Source { uint32_t lane; bool valid; };
Source shuffle_source(const Inst& inst, uint32_t lane, uint32_t b, uint32_t c) {
  const uint32_t clamp = c & 31, segment = c >> 8 & 31;
  const uint32_t max_lane = (lane & segment) | (clamp & ~segment), min_lane = lane & segment;
  b &= 31;
  int32_t j;
  bool valid;
  if (inst.has(Mod::Up)) j = int32_t(lane) - int32_t(b), valid = j >= int32_t(max_lane);
  else if (inst.has(Mod::Down)) j = int32_t(lane + b), valid = j <= int32_t(max_lane);
  else if (inst.has(Mod::Bfly)) j = int32_t(lane ^ b), valid = j <= int32_t(max_lane);
  else j = int32_t(min_lane | (b & ~segment)), valid = j <= int32_t(max_lane);
  return {valid ? uint32_t(j) : lane, valid};
}

template <class T> T reduced(const Inst& inst, T a, T b) {
  if (inst.has(Mod::Add)) return T(uint32_t(a) + uint32_t(b));
  if (inst.has(Mod::Min)) return std::min(a, b);
  if (inst.has(Mod::Max)) return std::max(a, b);
  if (inst.has(Mod::And)) return T(a & b);
  if (inst.has(Mod::Or)) return T(a | b);
  return T(a ^ b);
}

}  // namespace

// Performs the operation the given lanes are parked at. Lanes outside the member mask take no part in results; what they get themselves is undefined.
void Machine::complete(uint32_t warp, uint32_t lanes) {
  Thread* const t = &threads_[size_t(warp) * kWarp];
  Thread& first = t[std::countr_zero(lanes)];
  const Inst& inst = *first.waiting->inst;
  const uint32_t members = lanes & member_mask(first);
  uint64_t value[kWarp] = {};        // operands first: a destination may be a source of the same instruction
  uint32_t result[kWarp] = {};
  bool flag[kWarp] = {};
  const auto operand = [&](uint32_t i, int k) { return t[i].r[t[i].waiting->src[k]]; };

  switch (inst.op) {
    case Op::BarWarpSync: break;
    case Op::Activemask: for_each_lane(lanes, [&](uint32_t i) { result[i] = lanes; }); break;
    case Op::Shfl:
      for_each_lane(lanes, [&](uint32_t i) { value[i] = operand(i, 0); });
      for_each_lane(lanes, [&](uint32_t i) {
        const Source s = shuffle_source(inst, i, uint32_t(operand(i, 1)), uint32_t(operand(i, 2)));
        const bool present = lanes >> s.lane & 1;  // a lane that is not here has no value to give
        result[i] = uint32_t(value[present ? s.lane : i]);
        flag[i] = s.valid;
      });
      break;
    case Op::Vote: {
      uint32_t ballot = 0;
      for_each_lane(members, [&](uint32_t i) { ballot |= uint32_t(operand(i, 0) & 1) << i; });
      const bool all = ballot == members, any = ballot != 0;
      const uint32_t r = inst.has(Mod::Ballot) ? ballot : inst.has(Mod::All) ? all : inst.has(Mod::Any) ? any : all || !any;
      for_each_lane(lanes, [&](uint32_t i) { result[i] = r; });
      break;
    }
    case Op::Match: {
      const uint64_t bits = inst.type == Type::B32 ? 0xffffffffull : ~0ull;
      for_each_lane(lanes, [&](uint32_t i) { value[i] = operand(i, 0) & bits; });
      for_each_lane(lanes, [&](uint32_t i) {
        uint32_t equal = 0;
        for_each_lane(members, [&](uint32_t j) { equal |= uint32_t(value[j] == value[i]) << j; });
        flag[i] = equal == members;
        result[i] = inst.has(Mod::Any) || flag[i] ? equal : 0;
      });
      break;
    }
    default: {                       // redux
      uint32_t r = 0;
      bool is_first = true;
      for_each_lane(members, [&](uint32_t i) {
        const uint32_t v = uint32_t(operand(i, 0));
        r = is_first ? v : ptx::is_signed(inst.type) ? uint32_t(reduced(inst, int32_t(r), int32_t(v))) : reduced(inst, r, v);
        is_first = false;
      });
      for_each_lane(lanes, [&](uint32_t i) { result[i] = r; });
      break;
    }
  }
  for_each_lane(lanes, [&](uint32_t i) {
    const Step& s = *t[i].waiting;
    if (inst.op == Op::Vote && !inst.has(Mod::Ballot)) t[i].set<bool>(s.dest, result[i] != 0);
    else if (inst.op != Op::BarWarpSync) t[i].set<uint32_t>(s.dest, result[i]);
    if (inst.op == Op::Shfl || inst.op == Op::Match) t[i].set<bool>(s.dest2, flag[i]);
    release(t[i]);
  });
}

void Machine::run_block(uint64_t block) {
  start(block);
  const uint32_t warps = uint32_t((threads_.size() + kWarp - 1) / kWarp);
  int idle_rounds = 0;               // in which every thread that ran only used up its slice
  while (true) {
    bool ran = false, progressed = false, finished = true;
    for (Thread& t : threads_) {
      if (t.state == State::Ready || t.state == State::Yielded) {
        ran = true;
        run_thread(t);
        progressed |= t.state != State::Yielded;
      }
      finished &= t.state == State::Finished;
    }
    if (finished) return;
    bool released = false;
    for (uint32_t w = 0; w < warps; w++) released |= release_warp(w, idle_rounds >= kPatience);
    released |= release_barrier();
    if (released || progressed) { idle_rounds = 0; continue; }
    if (!ran) break;
    idle_rounds++;
    gw_rt_spin(launch_, ctx_);       // what they wait for may happen in another block
  }
  for (const Thread& t : threads_) {
    if (t.state == State::Waiting) fail(t, *t.waiting, GW_ERROR_LAUNCH_FAILURE, "all threads of the block wait for each other");
  }
}

uint64_t Machine::run(const Program& program, const GwLaunch& launch, WorkerCtx& ctx, uint64_t begin, uint64_t end) {
  program_ = &program, launch_ = &launch, ctx_ = &ctx;
  shared_bytes_ = ctx.shared ? std::max<size_t>(ctx.shared_cap, launch.shared_bytes) : 0;
  steps_ = 0;
  reserve(launch.threads_per_block, frame_bytes(*program.functions[0]) + kFrameAlign);
  for (uint64_t b = begin; b < end; b++) run_block(b);
  return steps_;
}

}  // namespace gw::interp
