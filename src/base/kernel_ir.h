// kernel_ir.h - the canonical kernel IR: scalar LLVM IR for ONE GPU thread. FROZEN CONTRACT.
//
// This is the hub of the engine. ptx::lower() produces it, jit canonicalisation normalises it, and everything else consumes it: the
// vectoriser, warp re-formation, tier 0, footprint analysis, lifting, time tiling, fusion. Any pass may clone and transform it and hand the
// result back to jit::Engine as a new kernel. There is no second IR.
//
// Form after lowering
//   void @entry(ptr noalias readonly %params, ptr noalias %shared)         one thread; returns by `ret void`
//   internal void @func(ptr %shared, ptr %ret0.., ptr %arg0..)             device functions; everything through memory
//   Module data layout and triple are the x86-64 host's. All pointers are address space 0.
//
// Form after canonicalisation (what every consumer except the interpreter sees; see jit/canonical.h)
//   - Calls to device functions are inlined unless recursive. Allocas that survive are true private arrays, in the entry block.
//   - One `ret`. No unreachable code, no `switch` with fewer than 4 cases. The CFG may be irreducible: consumers must cope or refuse.
//   - Every slot of KernelInfo is loaded exactly once, in the entry block. The only other loads from %params are at offsets that depend on the thread.
//   - No floating-point transformation has happened except constant folding with the source's rounding.
//
// Semantics
//   params      Loads from %params are `!invariant.load`, at offsets inside KernelInfo::params, natural alignment.
//   shared      A shared-space address in a register is an OFFSET below 2^32. Access = gep i8, ptr %shared, i64 zext(i32 off).
//               A generic pointer to shared memory is %shared + offset. Different blocks never see each other's shared memory. %shared is `noalias`: every
//               address of shared memory is derived from it, so stores to global memory cannot change shared memory.
//               THIS IS ONLY SOUND BECAUSE barriers and gw.warp.sync take %shared as an argument. Without the argument LLVM concludes that the call
//               cannot touch a noalias object and forwards a thread's own old store across the barrier, over what another thread wrote in between.
//               A back end that turns the barrier into a call or suspension of its own must keep passing %shared to it. Where one function runs all threads
//               of the block, the barrier may vanish: LLVM then sees every store.
//   private     .local memory = alloca. Addresses are ptrtoint(alloca). Threads never see each other's private memory. An alloca whose address escapes (it is
//               an argument of a call, is stored, returned or compared) has the natural contiguous byte layout for every thread; only an alloca all of whose
//               uses are the vectoriser's own loads and stores may be laid out interleaved between lanes.
//   global      Host virtual addresses. After address rebuild an access is gep(inttoptr(slot), integer expression), so the root is visible; an access
//               stays inside the allocation its root points into (or one past its end), as in C. Module variables are external globals @name with
//               runtime-owned storage.
//   constant    .const space cannot change while a launch runs. Loads from it carry `!invariant.load !{}` and `!gw.const !{}`. A transformation that puts
//               several launches into one function must turn such loads into parameters or drop both markers if the variable is written in between.
//   aliasing    Nothing is assumed about pointers in different slots. No TBAA, no `inbounds`, no nsw/nuw except on operations where
//               lowering proved them. Loads and stores are naturally aligned (PTX requires it); `volatile` is kept.
//   over-read   No byte outside the accesses of the program may be touched, not even read: an allocation may end at an unmapped page. Tails use masked or
//               shorter loads.
//   races       Unsynchronised conflicting accesses by different threads of one launch have the outcome of SOME interleaving at the granularity
//               of the PTX access (word tearing above 8 bytes is allowed). They are never undefined behaviour in the LLVM sense: a consumer must
//               not derive facts from "races cannot happen" that would break single-thread semantics.
//   atomics     atomicrmw / cmpxchg. syncscope("gw.cta"): shared memory or block scope; the block runs on one OS thread, so plain
//               instructions suffice. syncscope("gw.device"): needs a locked instruction or a proof. All `monotonic` unless a fence says more.
//   fences      `fence syncscope(...)`. gw.cta fences only order the compiler; gw.device fences are real.
//   progress    Threads of a warp may wait for each other (sm_70 schedules them independently): `while (cas(&lock, 0, 1));`, look-back scans, flags.
//               KernelInfo::may_spin marks these kernels. Running their lanes in lockstep hangs: the lane that got the lock waits at the loop exit for lanes that
//               wait for it. For may_spin kernels a back end either lets lanes that left such a loop run on to their next barrier, warp operation or exit before
//               the waiting lanes iterate again, or refuses. `scalar` must handle them: after a bounded number of iterations it calls gw_rt_spin() and
//               continues with another thread of the block. Blocks start in ascending order (rt::RegionOptions::ascending); such launches never use box,
//               threads or inline entries, nor a random schedule.
//   integers    Division by zero gives ~0, remainder by zero gives the dividend, INT_MIN / -1 = INT_MIN, INT_MIN % -1 = 0: lowering emits the guards.
//               Shift amounts above the width are clamped by lowering. Everything wraps.
//   fp          Strict IEEE per operation. Only instructions that carry `contract` may be fused, and that decision is made at lowering, once:
//               clones of a kernel compute identical bits. NaN payloads and signs are not preserved (any quiet NaN may replace another).
//               fp32 .ftz: see KernelInfo::ftz.
//   functions   There are no indirect calls. The value of a device function's address is a token (ptx::Source::function_token), the same in every kernel and
//               process; lowering turns an indirect call into a `switch` over the tokens of all address-taken functions with a compatible prototype, with
//               direct calls and gw.trap as default. So C++ virtual calls work across kernels, launches and code variants.
//   uniform     `!gw.uniform` on a conditional branch: the PTX said .uni. A hint only: the condition may still differ between warps.
//
// Everything a thread needs beyond ordinary instructions is a call to one of the functions below. All are `nounwind`; the ones marked
// (c) are `convergent` and may only be moved or duplicated together with their control context. Anything else that is called is a math
// function (`__gw_*`, `__nv_*`: memory(none) nounwind willreturn, signature in mathlib.h) or a runtime symbol of abi.h. Runtime symbols with effects
// (gw_rt_vprintf, gw_rt_malloc, gw_rt_free, gw_rt_assert) are called once per active lane, in ascending thread order.
#pragma once
#include <cstdint>
#include <string_view>

#include "base/types.h"

namespace gw::ir {

enum class Intr : uint8_t {
  None = 0,       // not a gw.* function
  // position; i32 () memory(none)
  Tid, Ntid, Ctaid, Nctaid,        // gw.tid.x .. gw.nctaid.z                 -> axis
  LaneId, WarpId, NWarpId,         // gw.laneid = t % 32, gw.warpid = t / 32, gw.nwarpid
  DynShared,                       // gw.dynshared: offset of dynamic shared memory
  GridId,                          // gw.gridid: i64
  SharedSize,                      // gw.sharedsize: i64
  ActiveMask,                      // (c) gw.activemask: lanes of the warp executing this instruction together
  // barriers (c). All threads of the block reach the same call site, or the launch ends with GW_ERROR_LAUNCH_FAILURE when all are stuck. The last
  // argument is %shared, always: see `shared` above. verify_canonical() rejects anything else.
  Barrier,                         // gw.barrier: void (ptr %shared)
  BarrierPopc, BarrierAnd, BarrierOr,  // i32 (i1, ptr) ; i1 (i1, ptr) ; i1 (i1, ptr): barrier plus reduction over the block
  // warp operations (c). `mask` is the PTX member mask (constant -1 for the unsynchronised forms);
  // values obtained from lanes that are inactive or outside the mask are unspecified, never undefined behaviour.
  WarpSync,                        // gw.warp.sync: void (i32 mask, ptr %shared): also orders memory between the lanes, like a barrier
  ShflUp, ShflDown, ShflBfly, ShflIdx,  // {i32, i1} (i32 v, i32 b, i32 c, i32 mask): full PTX semantics of b (lane) and c (clamp and split masks)
  VoteAll, VoteAny, VoteUni,       // i1 (i1, i32 mask)
  VoteBallot,                      // i32 (i1, i32 mask)
  MatchAll, MatchAny,              // {i32, i1} (i64, i32 mask); 32-bit keys are zero-extended
  Redux,                           // gw.redux.<op>.<ty>: T (T, i32 mask)      -> op, ty
  // arithmetic without an LLVM equivalent; memory(none)
  FMin, FMax,                      // gw.fmin.f32: PTX min/max: a NaN operand loses, -0 < +0          -> ty
  Rnd,                             // gw.rnd.<op>.<mode>.<ty>, op add sub mul div fma sqrt; mode rz rm rp    -> op, round, ty
  RndCvt,                          // gw.rnd.cvt.<mode>.<dst>.<src>            -> round, ty (dst), src
  Approx,                          // gw.approx.<fn>.<ty>, fn sin cos lg2 ex2 rsqrt rcp sqrt tanh      -> fn, ty; error bounds in mathlib.h
  // address classification; i1 (i64)
  IsShared, IsLocal, IsGlobal,     // gw.isspace.shared: resolved by comparing with %shared; local and global by address range
  // control; do not return to the thread
  Trap,                            // gw.trap: void (): the launch fails with GW_ERROR_LAUNCH_FAILURE
  Exit,                            // gw.exit: void (): this thread is finished (from inside a non-inlined function)
};

enum class Op : uint8_t { None, Add, Sub, Mul, Div, Fma, Sqrt, Min, Max, And, Or, Xor };
enum class Round : uint8_t { Nearest, Zero, Down, Up };
enum class ApproxFn : uint8_t { None, Sin, Cos, Lg2, Ex2, Rsqrt, Rcp, Sqrt, Tanh };

struct IntrInfo {
  Intr id = Intr::None;
  uint8_t axis = 0;                  // 0 x, 1 y, 2 z
  Op op = Op::None;
  Round round = Round::Nearest;
  ApproxFn fn = ApproxFn::None;
  Ty ty = Ty::I32, src = Ty::I32;    // integer kinds: signedness is in is_signed
  bool is_signed = false;            // redux min/max on s32/s64, conversions from or to signed integers
  bool convergent = false;
  explicit operator bool() const { return id != Intr::None; }
};
// Decode a callee name. Returns {None} for anything that is not exactly one of the names above.
IntrInfo parse(std::string_view callee);

inline constexpr std::string_view kScopeBlock = "gw.cta", kScopeDevice = "gw.device";  // syncscope names
inline constexpr std::string_view kUniformMD = "gw.uniform", kConstMD = "gw.const";     // metadata kinds
inline constexpr uint32_t kWarp = 32;

}  // namespace gw::ir
