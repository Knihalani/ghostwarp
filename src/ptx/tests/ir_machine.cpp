#include "ir_machine.h"

#include <immintrin.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <ucontext.h>

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "mathlib/mathlib.h"
#include "support/mini_jit.h"

namespace gwt {
namespace {

constexpr size_t kStack = 256 << 10;

enum class Warp : uint8_t {
  Sync, Up, Down, Bfly, Idx, All, Any, Uni, Ballot, MatchAll, MatchAny, ActiveMask,
  Add, MinSigned, MinUnsigned, MaxSigned, MaxUnsigned, And, Or, Xor,
};

struct Fiber {
  enum class State : uint8_t { Ready, AtBarrier, AtWarpOperation, Finished } state = State::Ready;
  ucontext_t context;
  std::unique_ptr<char[]> stack;
  uint32_t index = 0;
  // the pending operation
  bool vote = false;
  Warp operation = Warp::Sync;
  const void* site = nullptr;        // the calling instruction
  uint64_t value = 0;
  uint32_t b = 0, c = 0, mask = 0;
  // and its results
  uint32_t yes = 0, all = 0;         // barrier
  uint32_t result = 0;
  bool flag = false;
};

struct Block {
  const gw::GwLaunch* launch;
  gw::Dim3 position;
  char* shared;
  std::vector<Fiber> fibers;
  ucontext_t scheduler;
  Fiber* running = nullptr;
  std::string failure;
  void (*kernel)(const void*, void*);
};
thread_local Block* block;

Fiber& self() { return *block->running; }
void suspend(Fiber::State state) {
  Fiber& f = self();
  f.state = state;
  swapcontext(&f.context, &block->scheduler);
}
[[noreturn]] void finish() {
  suspend(Fiber::State::Finished);
  __builtin_unreachable();
}

// ---- position ----

template <int Axis> uint32_t tid() {
  const uint32_t* const n = block->launch->block;
  const uint32_t i = self().index;
  return Axis == 0 ? i % n[0] : Axis == 1 ? i / n[0] % n[1] : i / n[0] / n[1];
}
template <int Axis> uint32_t ntid() { return block->launch->block[Axis]; }
template <int Axis> uint32_t ctaid() { return block->position[Axis]; }
template <int Axis> uint32_t nctaid() { return block->launch->grid[Axis]; }
uint32_t lane_id() { return self().index % 32; }
uint32_t warp_id() { return self().index / 32; }
uint32_t warp_count() { return (block->launch->threads_per_block + 31) / 32; }
uint32_t dynamic_shared() { return block->launch->dynamic_shared; }
uint64_t shared_size() { return block->launch->shared_bytes; }
uint64_t grid_id() { return block->launch->grid_id; }

bool is_shared(uint64_t a) { return a - uint64_t(block->shared) < block->launch->shared_bytes; }
bool is_local(uint64_t a) { return a - uint64_t(self().stack.get()) < kStack; }
bool is_global(uint64_t a) { return !is_shared(a) && !is_local(a); }

void trap() {
  if (block->failure.empty()) block->failure = "trap";
  finish();
}

// ---- barriers and warp operations ----

void barrier(void*) { suspend(Fiber::State::AtBarrier); }
// An i1 argument comes in a register whose other bits are arbitrary, unlike a bool.
struct Bit {
  uint32_t bits;
  operator bool() const { return bits & 1; }
};
Fiber& vote(bool p) {
  self().vote = p;
  suspend(Fiber::State::AtBarrier);
  return self();
}
uint32_t barrier_popc(Bit p, void*) { return vote(p).yes; }
bool barrier_and(Bit p, void*) { return vote(p).yes == self().all; }
bool barrier_or(Bit p, void*) { return vote(p).yes != 0; }

struct Pair { uint64_t value, flag; };  // {i32, i1} comes back in two registers

Fiber& exchange(Warp operation, const void* site, uint64_t value, uint32_t mask, uint32_t b = 0, uint32_t c = 0) {
  Fiber& f = self();
  f.operation = operation, f.site = site, f.value = value, f.mask = mask, f.b = b, f.c = c;
  suspend(Fiber::State::AtWarpOperation);
  return f;
}
#define SITE __builtin_return_address(0)
void warp_sync(uint32_t mask, void*) { exchange(Warp::Sync, SITE, 0, mask); }
template <Warp Op> Pair shuffle(uint32_t v, uint32_t b, uint32_t c, uint32_t mask) {
  const Fiber& f = exchange(Op, SITE, v, mask, b, c);
  return {f.result, f.flag};
}
template <Warp Op> uint32_t vote_all(Bit p, uint32_t mask) { return exchange(Op, SITE, bool(p), mask).result; }
template <Warp Op> Pair match(uint64_t v, uint32_t mask) {
  const Fiber& f = exchange(Op, SITE, v, mask);
  return {f.result, f.flag};
}
uint32_t active_mask() { return exchange(Warp::ActiveMask, SITE, 0, ~0u).result; }
template <Warp Op> uint32_t reduce(uint32_t v, uint32_t mask) { return exchange(Op, SITE, v, mask).result; }

uint32_t combine(Warp op, uint32_t a, uint32_t b) {
  switch (op) {
    case Warp::Add: return a + b;
    case Warp::MinSigned: return uint32_t(std::min(int32_t(a), int32_t(b)));
    case Warp::MaxSigned: return uint32_t(std::max(int32_t(a), int32_t(b)));
    case Warp::MinUnsigned: return std::min(a, b);
    case Warp::MaxUnsigned: return std::max(a, b);
    case Warp::And: return a & b;
    case Warp::Or: return a | b;
    default: return a ^ b;
  }
}

// The value lane `lane` gets out of a group, by the definitions of the PTX manual.
void resolve(Fiber* warp, uint32_t group, uint32_t lane) {
  Fiber& f = warp[lane];
  const uint32_t members = group & f.mask;
  uint32_t ballot = 0, equal = 0;
  bool first = true;
  uint32_t reduced = 0;
  for (uint32_t i = 0; i < 32; i++) {
    if (!(members >> i & 1)) continue;
    ballot |= uint32_t(warp[i].value & 1) << i;
    equal |= uint32_t(warp[i].value == f.value) << i;
    reduced = first ? uint32_t(warp[i].value) : combine(f.operation, reduced, uint32_t(warp[i].value));
    first = false;
  }
  const uint32_t clamp = f.c & 31, split = f.c >> 8 & 31, b = f.b & 31;
  const int high = int((lane & split) | (clamp & ~split)), low = int(lane & split);
  const auto read = [&](int from, bool in_range) {
    f.flag = in_range;
    f.result = uint32_t(in_range && group >> from & 1 ? warp[from].value : f.value);
  };
  switch (f.operation) {
    case Warp::Sync: return;
    case Warp::Up: return read(int(lane) - int(b), int(lane) - int(b) >= high);
    case Warp::Down: return read(int(lane + b), int(lane + b) <= high);
    case Warp::Bfly: return read(int(lane ^ b), int(lane ^ b) <= high);
    case Warp::Idx: return read(low | int(b & ~split), (low | int(b & ~split)) <= high);
    case Warp::All: f.result = ballot == members; return;
    case Warp::Any: f.result = ballot != 0; return;
    case Warp::Uni: f.result = ballot == members || ballot == 0; return;
    case Warp::Ballot: f.result = ballot; return;
    case Warp::MatchAll: f.flag = equal == members, f.result = f.flag ? members : 0; return;
    case Warp::MatchAny: f.result = equal; return;
    case Warp::ActiveMask: f.result = group; return;
    default: f.result = reduced; return;
  }
}

// Completes groups whose living members have all arrived at the same call.
bool release_warp(Fiber* warp, uint32_t lanes) {
  uint32_t living = 0;
  for (uint32_t i = 0; i < lanes; i++) if (warp[i].state != Fiber::State::Finished) living |= 1u << i;
  bool any = false;
  for (uint32_t lane = 0; lane < lanes; lane++) {
    if (warp[lane].state != Fiber::State::AtWarpOperation) continue;
    uint32_t group = 0;
    for (uint32_t i = 0; i < lanes; i++) {
      if (warp[i].state == Fiber::State::AtWarpOperation && warp[i].site == warp[lane].site && warp[i].mask == warp[lane].mask) group |= 1u << i;
    }
    if (warp[lane].mask != ~0u && (warp[lane].mask & living & ~group)) continue;
    // Values are only replaced by results when all have been computed: results live in fields of their own.
    for (uint32_t i = 0; i < lanes; i++) if (group >> i & 1) resolve(warp, group, i);
    for (uint32_t i = 0; i < lanes; i++) if (group >> i & 1) warp[i].state = Fiber::State::Ready;
    any = true;
  }
  return any;
}

bool release_barrier(std::vector<Fiber>& fibers) {
  uint32_t yes = 0, all = 0;
  for (Fiber& f : fibers) {
    if (f.state == Fiber::State::Finished) continue;
    if (f.state != Fiber::State::AtBarrier) return false;
    yes += f.vote, all++;
  }
  for (Fiber& f : fibers) {
    if (f.state == Fiber::State::Finished) continue;
    f.yes = yes, f.all = all, f.vote = false;
    f.state = Fiber::State::Ready;
  }
  return all != 0;
}

void fiber_main() {
  block->kernel(block->launch->params, block->shared);
  finish();
}

std::string run_block() {
  for (uint32_t i = 0; i < block->fibers.size(); i++) {
    Fiber& f = block->fibers[i];
    f.state = Fiber::State::Ready;
    f.index = i;
    f.vote = false;
    if (!f.stack) f.stack.reset(new char[kStack]);
    getcontext(&f.context);
    f.context.uc_stack.ss_sp = f.stack.get(), f.context.uc_stack.ss_size = kStack;
    f.context.uc_link = nullptr;
    makecontext(&f.context, fiber_main, 0);
  }
  while (true) {
    bool living = false;
    for (Fiber& f : block->fibers) {
      if (f.state == Fiber::State::Ready) {
        block->running = &f;
        swapcontext(&block->scheduler, &f.context);
        if (!block->failure.empty()) return block->failure;
      }
      living |= f.state != Fiber::State::Finished;
    }
    if (!living) return "";
    bool released = false;
    for (size_t w = 0; w < block->fibers.size(); w += 32) {
      released |= release_warp(&block->fibers[w], uint32_t(std::min<size_t>(32, block->fibers.size() - w)));
    }
    if (!released && !release_barrier(block->fibers)) return "deadlock";
  }
}

// ---- arithmetic ----

template <class T> T minimum(T a, T b) {
  if (std::isnan(double(a))) return b;
  if (std::isnan(double(b))) return a;
  return a == b ? (std::signbit(double(a)) ? a : b) : a < b ? a : b;
}
template <class T> T maximum(T a, T b) {
  if (std::isnan(double(a))) return b;
  if (std::isnan(double(b))) return a;
  return a == b ? (std::signbit(double(a)) ? b : a) : a > b ? a : b;
}

template <unsigned Rc> struct Directed {
  Directed() : saved(_mm_getcsr()) { _mm_setcsr((saved & ~0x6000u) | Rc); }
  ~Directed() { _mm_setcsr(saved); }
  const unsigned saved;
};
template <unsigned Rc, class T, char Op> T rounded(T a, T b) {
  const Directed<Rc> scope;
  volatile T x = a, y = b;
  volatile T r = Op == '+' ? x + y : Op == '-' ? x - y : Op == '*' ? x * y : x / y;
  return r;
}
template <unsigned Rc, class T> T rounded_fma(T a, T b, T c) {
  const Directed<Rc> scope;
  volatile T x = a, y = b, z = c;
  volatile T r = std::fma(T(x), T(y), T(z));
  return r;
}
template <unsigned Rc, class T> T rounded_sqrt(T a) {
  const Directed<Rc> scope;
  volatile T x = a;
  volatile T r = std::sqrt(T(x));
  return r;
}
template <unsigned Rc, class To, class From> To rounded_conversion(From a) {
  if (a == 0) return To(a);          // compilers convert 64-bit integers with a subtraction, which gives -0 when rounding down
  const Directed<Rc> scope;
  volatile From x = a;
  volatile To r = To(From(x));
  return r;
}
// The two conversions to f16 that have no plain cast with a rounding mode: the nearest f16 first, then a step if it is on the wrong side.
template <unsigned Rc, class From> _Float16 rounded_half(From a) {
  const _Float16 near = _Float16(a);
  const From back = From(near);
  if (std::isnan(a) || back == a) return near;
  uint16_t bits = std::bit_cast<uint16_t>(near);
  const bool negative = std::signbit(a);
  const bool too_big = std::fabs(back) > std::fabs(a);
  const bool want_bigger = Rc == _MM_ROUND_TOWARD_ZERO ? false : Rc == _MM_ROUND_UP ? !negative : negative;
  if (too_big && !want_bigger) bits--;
  if (!too_big && want_bigger) bits++;
  return std::bit_cast<_Float16>(bits);
}

template <class F> void* address(F* f) { return reinterpret_cast<void*>(f); }

template <unsigned Rc> void add_rounding(const char* mode, std::map<std::string, void*>& m) {
  const auto name = [&](const std::string& op, const char* type) { return "gw.rnd." + op + "." + mode + "." + type; };
  const auto both = [&](const char* op, void* f32, void* f64) { m[name(op, "f32")] = f32, m[name(op, "f64")] = f64; };
  both("add", address(rounded<Rc, float, '+'>), address(rounded<Rc, double, '+'>));
  both("sub", address(rounded<Rc, float, '-'>), address(rounded<Rc, double, '-'>));
  both("mul", address(rounded<Rc, float, '*'>), address(rounded<Rc, double, '*'>));
  both("div", address(rounded<Rc, float, '/'>), address(rounded<Rc, double, '/'>));
  both("fma", address(rounded_fma<Rc, float>), address(rounded_fma<Rc, double>));
  both("sqrt", address(rounded_sqrt<Rc, float>), address(rounded_sqrt<Rc, double>));
  const std::string cvt = std::string("gw.rnd.cvt.") + mode + ".";
  m[cvt + "f32.f64"] = address(rounded_conversion<Rc, float, double>);
  m[cvt + "f16.f32"] = address(rounded_half<Rc, float>);
  m[cvt + "f16.f64"] = address(rounded_half<Rc, double>);
  m[cvt + "f32.u32"] = address(rounded_conversion<Rc, float, uint32_t>);
  m[cvt + "f32.s32"] = address(rounded_conversion<Rc, float, int32_t>);
  m[cvt + "f32.u64"] = address(rounded_conversion<Rc, float, uint64_t>);
  m[cvt + "f32.s64"] = address(rounded_conversion<Rc, float, int64_t>);
  m[cvt + "f64.u64"] = address(rounded_conversion<Rc, double, uint64_t>);
  m[cvt + "f64.s64"] = address(rounded_conversion<Rc, double, int64_t>);
  // Every 32-bit integer is far inside or far outside the range of f16, where float is exact or does not matter.
  // Arguments of 16 bits arrive in registers whose upper bits mean nothing: IR without signext does not extend them.
  m[cvt + "f16.u16"] = address(+[](uint32_t v) { return rounded_half<Rc, float>(float(uint16_t(v))); });
  m[cvt + "f16.s16"] = address(+[](uint32_t v) { return rounded_half<Rc, float>(float(int16_t(v))); });
  m[cvt + "f16.u32"] = address(+[](uint32_t v) { return rounded_half<Rc, double>(double(v)); });
  m[cvt + "f16.s32"] = address(+[](int32_t v) { return rounded_half<Rc, double>(double(v)); });
  m[cvt + "f16.u64"] = address(+[](uint64_t v) { return rounded_half<Rc, double>(double(v)); });
  m[cvt + "f16.s64"] = address(+[](int64_t v) { return rounded_half<Rc, double>(double(v)); });
}

const std::map<std::string, void*>& functions() {
  static const std::map<std::string, void*> table = [] {
    std::map<std::string, void*> m = {
        {"gw.tid.x", address(tid<0>)}, {"gw.tid.y", address(tid<1>)}, {"gw.tid.z", address(tid<2>)},
        {"gw.ntid.x", address(ntid<0>)}, {"gw.ntid.y", address(ntid<1>)}, {"gw.ntid.z", address(ntid<2>)},
        {"gw.ctaid.x", address(ctaid<0>)}, {"gw.ctaid.y", address(ctaid<1>)}, {"gw.ctaid.z", address(ctaid<2>)},
        {"gw.nctaid.x", address(nctaid<0>)}, {"gw.nctaid.y", address(nctaid<1>)}, {"gw.nctaid.z", address(nctaid<2>)},
        {"gw.laneid", address(lane_id)}, {"gw.warpid", address(warp_id)}, {"gw.nwarpid", address(warp_count)},
        {"gw.dynshared", address(dynamic_shared)}, {"gw.sharedsize", address(shared_size)}, {"gw.gridid", address(grid_id)},
        {"gw.isspace.shared", address(is_shared)}, {"gw.isspace.local", address(is_local)}, {"gw.isspace.global", address(is_global)},
        {"gw.trap", address(trap)}, {"gw.exit", address(finish)},
        {"gw.barrier", address(barrier)}, {"gw.barrier.popc", address(barrier_popc)}, {"gw.barrier.and", address(barrier_and)},
        {"gw.barrier.or", address(barrier_or)}, {"gw.warp.sync", address(warp_sync)}, {"gw.activemask", address(active_mask)},
        {"gw.shfl.up", address(shuffle<Warp::Up>)}, {"gw.shfl.down", address(shuffle<Warp::Down>)},
        {"gw.shfl.bfly", address(shuffle<Warp::Bfly>)}, {"gw.shfl.idx", address(shuffle<Warp::Idx>)},
        {"gw.vote.all", address(vote_all<Warp::All>)}, {"gw.vote.any", address(vote_all<Warp::Any>)},
        {"gw.vote.uni", address(vote_all<Warp::Uni>)}, {"gw.vote.ballot", address(vote_all<Warp::Ballot>)},
        {"gw.match.all", address(match<Warp::MatchAll>)}, {"gw.match.any", address(match<Warp::MatchAny>)},
        {"gw.redux.min.s32", address(reduce<Warp::MinSigned>)}, {"gw.redux.max.s32", address(reduce<Warp::MaxSigned>)},
        {"gw.redux.min.u32", address(reduce<Warp::MinUnsigned>)}, {"gw.redux.max.u32", address(reduce<Warp::MaxUnsigned>)},
        {"gw.fmin.f16", address(minimum<_Float16>)}, {"gw.fmin.f32", address(minimum<float>)}, {"gw.fmin.f64", address(minimum<double>)},
        {"gw.fmax.f16", address(maximum<_Float16>)}, {"gw.fmax.f32", address(maximum<float>)}, {"gw.fmax.f64", address(maximum<double>)},
    };
    for (const char* type : {"s32", "u32", "b32"}) {
      m[std::string("gw.redux.add.") + type] = address(reduce<Warp::Add>);
      m[std::string("gw.redux.and.") + type] = address(reduce<Warp::And>);
      m[std::string("gw.redux.or.") + type] = address(reduce<Warp::Or>);
      m[std::string("gw.redux.xor.") + type] = address(reduce<Warp::Xor>);
    }
    add_rounding<_MM_ROUND_TOWARD_ZERO>("rz", m);
    add_rounding<_MM_ROUND_DOWN>("rm", m);
    add_rounding<_MM_ROUND_UP>("rp", m);
    return m;
  }();
  return table;
}

// Math functions are evaluated by the host-side evaluator of the math library, exactly like in the interpreter: gives each one a body that calls it.
void define_math(llvm::Module& m) {
  std::vector<std::pair<llvm::Function*, const gw::mathlib::FunctionInfo*>> found;
  for (llvm::Function& f : m) {
    if (!f.isDeclaration()) continue;
    if (const auto* info = gw::mathlib::lookup(std::string_view(f.getName().data(), f.getName().size()))) found.push_back({&f, info});
  }
  for (const auto& [f, info] : found) {
    llvm::IRBuilder<> b(llvm::BasicBlock::Create(m.getContext(), "entry", f));
    const bool wide = info->ty == gw::Ty::F64;
    llvm::Type* const number = wide ? b.getDoubleTy() : b.getFloatTy();
    llvm::Type* const results = llvm::StructType::get(number, number);
    llvm::Value* const in = b.CreateAlloca(llvm::ArrayType::get(b.getDoubleTy(), 4));
    llvm::Value* const out = b.CreateAlloca(results);
    for (llvm::Argument& a : f->args()) {
      llvm::Value* const v = a.getType()->isHalfTy() ? b.CreateFPExt(&a, number) : static_cast<llvm::Value*>(&a);
      b.CreateStore(v, b.CreateConstGEP1_64(number, in, a.getArgNo()));
    }
    auto* const eval_type = llvm::FunctionType::get(b.getInt1Ty(), {b.getPtrTy(), b.getPtrTy(), b.getPtrTy()}, false);
    llvm::Value* const eval = b.CreateIntToPtr(b.getInt64(uint64_t(&gw::mathlib::eval)), b.getPtrTy());
    b.CreateCall(eval_type, eval, {b.CreateIntToPtr(b.getInt64(uint64_t(info)), b.getPtrTy()), in, out});
    llvm::Type* const wanted = f->getReturnType();
    f->removeFnAttr(llvm::Attribute::Memory);
    if (wanted->isHalfTy()) b.CreateRet(b.CreateFPTrunc(b.CreateLoad(number, out), wanted));
    else b.CreateRet(b.CreateLoad(wanted, out));
  }
}

}  // namespace

struct IrMachine::Impl {
  MiniJit jit;
  gw::KernelInfo info;
  void (*kernel)(const void*, void*) = nullptr;
};

IrMachine::IrMachine(gw::ptx::Lowered kernel, std::unique_ptr<llvm::LLVMContext> context, const Symbols& symbols, bool optimise) : p_(new Impl) {
  p_->info = kernel.info;
  define_math(*kernel.module);
  for (const auto& [name, f] : functions()) p_->jit.define(name.c_str(), f);
  for (const auto& [name, storage] : symbols) p_->jit.define(name.c_str(), storage);
  p_->jit.add(std::move(kernel.module), std::move(context), optimise);
  p_->kernel = p_->jit.fn<void (*)(const void*, void*)>(p_->info.name.c_str());
}
IrMachine::~IrMachine() = default;

std::string IrMachine::run(const gw::GwLaunch& launch) {
  if (!p_->kernel) return "no code";
  const FloatMode mode(p_->info.mxcsr(0));
  std::vector<uint64_t> shared(launch.shared_bytes / 8 + 16);
  Block state;
  state.launch = &launch, state.kernel = p_->kernel;
  state.shared = reinterpret_cast<char*>((uint64_t(shared.data()) + 63) & ~63ull);
  state.fibers.resize(launch.threads_per_block);
  block = &state;
  std::string failure;
  for (uint64_t b = 0; b < launch.nblocks && failure.empty(); b++) {
    state.position = {uint32_t(b % launch.grid[0]), uint32_t(b / launch.grid[0] % launch.grid[1]), uint32_t(b / launch.grid[0] / launch.grid[1])};
    failure = run_block();
  }
  block = nullptr;
  return failure;
}

FloatMode::FloatMode(uint32_t mxcsr) : saved_(_mm_getcsr()) { _mm_setcsr(mxcsr); }
FloatMode::~FloatMode() { _mm_setcsr(saved_); }

}  // namespace gwt
