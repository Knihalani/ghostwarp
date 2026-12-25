// cuda_shim.h - one kernel source, two compilers: clang's NVPTX back end (for the oracle and the engine) and the host compiler (for the host leg, see
// host_leg.cpp). No CUDA headers are needed. Everything here is defined for all inputs, so programs made of it have no undefined behaviour.
#pragma once

using i8 = signed char;
using u8 = unsigned char;
using i16 = short;
using u16 = unsigned short;
using i32 = int;
using u32 = unsigned;
using i64 = long long;
using u64 = unsigned long long;
using f32 = float;
using f64 = double;

#ifdef __CUDA__  // ---- device ------------------------------------------------------------------------------------------------------------------

#define DEVICE __attribute__((device))
#define KERNEL extern "C" __attribute__((global)) void
#ifdef FUZZ_WHOLE_PROGRAM
#include "cuda_driver.h"  // a complete CUDA program, see cuda_program.py
#endif
#define SHARED __attribute__((shared))
#define CONSTANT __attribute__((constant, used))
#define GLOBAL __attribute__((device, used))
#define FUNCTION static DEVICE __attribute__((noinline))
#define INLINE DEVICE __attribute__((always_inline)) static inline

INLINE u32 TIDX() { return __nvvm_read_ptx_sreg_tid_x(); }
INLINE u32 TIDY() { return __nvvm_read_ptx_sreg_tid_y(); }
INLINE u32 TIDZ() { return __nvvm_read_ptx_sreg_tid_z(); }
INLINE u32 NTX() { return __nvvm_read_ptx_sreg_ntid_x(); }
INLINE u32 NTY() { return __nvvm_read_ptx_sreg_ntid_y(); }
INLINE u32 NTZ() { return __nvvm_read_ptx_sreg_ntid_z(); }
INLINE u32 CTX() { return __nvvm_read_ptx_sreg_ctaid_x(); }
INLINE u32 CTY() { return __nvvm_read_ptx_sreg_ctaid_y(); }
INLINE u32 CTZ() { return __nvvm_read_ptx_sreg_ctaid_z(); }
INLINE u32 NCX() { return __nvvm_read_ptx_sreg_nctaid_x(); }
INLINE u32 NCY() { return __nvvm_read_ptx_sreg_nctaid_y(); }
INLINE u32 NCZ() { return __nvvm_read_ptx_sreg_nctaid_z(); }
INLINE void BARRIER() { __nvvm_bar_sync(0); }

INLINE f32 SQRTF(f32 x) { return __nvvm_sqrt_rn_f(x); }
INLINE f64 SQRTD(f64 x) { return __nvvm_sqrt_rn_d(x); }
INLINE f32 FMAF(f32 a, f32 b, f32 c) { return __nvvm_fma_rn_f(a, b, c); }
INLINE f64 FMAD(f64 a, f64 b, f64 c) { return __nvvm_fma_rn_d(a, b, c); }
INLINE f32 FMINF(f32 a, f32 b) { return __nvvm_fmin_f(a, b); }
INLINE f32 FMAXF(f32 a, f32 b) { return __nvvm_fmax_f(a, b); }
INLINE u32 POPC(u32 x) { return __builtin_popcount(x); }
INLINE u32 CLZ(u32 x) { return x ? __builtin_clz(x) : 32; }
INLINE u32 BREV(u32 x) { return __builtin_bitreverse32(x); }
INLINE u32 MULHI(u32 a, u32 b) { return __nvvm_mulhi_ui(a, b); }
INLINE i32 IMULHI(i32 a, i32 b) { return __nvvm_mulhi_i(a, b); }

// Warp operations of full warps.
// c: bits 0-4 clamp, bits 8-12 segment mask, as in the shfl instruction.
INLINE u32 SHUFFLE_XOR(u32 v, u32 m, u32 c = 31u) { return __nvvm_shfl_sync_bfly_i32(~0u, v, m, c); }
INLINE u32 BROADCAST(u32 v, u32 lane, u32 c = 31u) { return __nvvm_shfl_sync_idx_i32(~0u, v, lane, c); }
INLINE u32 SHUFFLE_UP(u32 v, u32 n, u32 c) { return __nvvm_shfl_sync_up_i32(~0u, v, n, c); }
INLINE u32 SHUFFLE_DOWN(u32 v, u32 n, u32 c) { return __nvvm_shfl_sync_down_i32(~0u, v, n, c); }
INLINE u32 BALLOT(bool p) { return __nvvm_vote_ballot_sync(~0u, p); }

// Instructions whose corner cases C++ leaves undefined, straight from PTX.
#define PTX2(name, R, rc, A, ac, B, bc, text) INLINE R name(A a, B b) { R r; asm(text " %0, %1, %2;" : rc(r) : ac(a), bc(b)); return r; }
#define PTX1(name, R, rc, A, ac, text) INLINE R name(A a) { R r; asm(text " %0, %1;" : rc(r) : ac(a)); return r; }
PTX2(RAW_SHL, u32, "=r", u32, "r", u32, "r", "shl.b32")
PTX2(RAW_SHR_U, u32, "=r", u32, "r", u32, "r", "shr.u32")
PTX2(RAW_SHR_S, i32, "=r", i32, "r", u32, "r", "shr.s32")
PTX2(RAW_SHL64, u64, "=l", u64, "l", u32, "r", "shl.b64")
PTX2(RAW_SHR_S64, i64, "=l", i64, "l", u32, "r", "shr.s64")
PTX2(RAW_ADD_SAT, f32, "=f", f32, "f", f32, "f", "add.rn.sat.f32")
PTX2(RAW_LTU, u32, "=r", f32, "f", f32, "f", "set.ltu.u32.f32")
PTX1(RAW_F2I, i32, "=r", f32, "f", "cvt.rzi.s32.f32")
PTX1(RAW_F2U, u32, "=r", f32, "f", "cvt.rni.u32.f32")
PTX1(RAW_F2L, i64, "=l", f32, "f", "cvt.rmi.s64.f32")
PTX1(RAW_L2F, f32, "=f", i64, "l", "cvt.rn.f32.s64")
INLINE u32 RAW_BFE(i32 a, u32 position, u32 length) {
  u32 r;
  asm("bfe.s32 %0, %1, %2, %3;" : "=r"(r) : "r"(a), "r"(position), "r"(length));
  return r;
}
INLINE u32 RAW_SHF(u32 a, u32 b, u32 n) {
  u32 r;
  asm("shf.l.clamp.b32 %0, %1, %2, %3;" : "=r"(r) : "r"(a), "r"(b), "r"(n));
  return r;
}

#define ATOMIC_ADD(p, v) __atomic_fetch_add(p, v, __ATOMIC_RELAXED)
#define ATOMIC_XOR(p, v) __atomic_fetch_xor(p, v, __ATOMIC_RELAXED)
#define ATOMIC_OR(p, v) __atomic_fetch_or(p, v, __ATOMIC_RELAXED)
#define ATOMIC_MAX(p, v) __nvvm_atom_max_gen_ui(p, v)
#define ATOMIC_MIN(p, v) __nvvm_atom_min_gen_ui(p, v)
INLINE u32 ATOMIC_CAS(u32* p, u32 expected, u32 desired) {
  u32 r;
  asm volatile("atom.cas.b32 %0, [%1], %2, %3;" : "=r"(r) : "l"(p), "r"(expected), "r"(desired) : "memory");
  return r;
}
INLINE u32 ATOMIC_EXCHANGE(u32* p, u32 v) {
  u32 r;
  asm volatile("atom.exch.b32 %0, [%1], %2;" : "=r"(r) : "l"(p), "r"(v) : "memory");
  return r;
}
INLINE f32 ATOMIC_ADDF(f32* p, f32 v) {
  f32 r;
  asm volatile("atom.add.f32 %0, [%1], %2;" : "=f"(r) : "l"(p), "f"(v) : "memory");
  return r;
}
INLINE void FENCE() { __nvvm_membar_gl(); }
template <class T>
INLINE T VOLATILE_LOAD(const T* p) { return *(const volatile T*)p; }
template <class T>
INLINE void VOLATILE_STORE(T* p, T v) { *(volatile T*)p = v; }

extern "C" DEVICE int vprintf(const char*, const char*);

#else  // ---- host ------------------------------------------------------------------------------------------------------------------------------

#include <cmath>
#include <cstdint>
#include <cstring>

#include "parameters.h"

#define DEVICE
#define KERNEL extern "C" void
#define SHARED static
#define CONSTANT
#define GLOBAL
#define FUNCTION static __attribute__((noinline))
#define INLINE __attribute__((unused)) static inline

// Defined by host_leg.cpp, which runs every GPU thread as a fiber.
struct HostThread {
  u32 tid[3], ntid[3], ctaid[3], nctaid[3], lane, warp;
};
extern HostThread* host_thread;
void host_barrier();
u32 host_shuffle(u32 value, int source);
u32 host_ballot(bool);

INLINE u32 TIDX() { return host_thread->tid[0]; }
INLINE u32 TIDY() { return host_thread->tid[1]; }
INLINE u32 TIDZ() { return host_thread->tid[2]; }
INLINE u32 NTX() { return host_thread->ntid[0]; }
INLINE u32 NTY() { return host_thread->ntid[1]; }
INLINE u32 NTZ() { return host_thread->ntid[2]; }
INLINE u32 CTX() { return host_thread->ctaid[0]; }
INLINE u32 CTY() { return host_thread->ctaid[1]; }
INLINE u32 CTZ() { return host_thread->ctaid[2]; }
INLINE u32 NCX() { return host_thread->nctaid[0]; }
INLINE u32 NCY() { return host_thread->nctaid[1]; }
INLINE u32 NCZ() { return host_thread->nctaid[2]; }
INLINE void BARRIER() { host_barrier(); }

INLINE f32 SQRTF(f32 x) { return __builtin_sqrtf(x); }
INLINE f64 SQRTD(f64 x) { return __builtin_sqrt(x); }
INLINE f32 FMAF(f32 a, f32 b, f32 c) { return fmaf(a, b, c); }
INLINE f64 FMAD(f64 a, f64 b, f64 c) { return fma(a, b, c); }
INLINE f32 FMINF(f32 a, f32 b) { return a != a ? b : b != b ? a : a == b ? (std::signbit(a) ? a : b) : a < b ? a : b; }
INLINE f32 FMAXF(f32 a, f32 b) { return a != a ? b : b != b ? a : a == b ? (std::signbit(a) ? b : a) : a > b ? a : b; }
INLINE u32 POPC(u32 x) { return __builtin_popcount(x); }
INLINE u32 CLZ(u32 x) { return x ? __builtin_clz(x) : 32; }
INLINE u32 BREV(u32 x) { return __builtin_bitreverse32(x); }
INLINE u32 MULHI(u32 a, u32 b) { return (u64)a * b >> 32; }
INLINE i32 IMULHI(i32 a, i32 b) { return (i64)a * b >> 32; }

// Written from the semantics in the PTX manual, independently of the oracle: a lane whose source is out of range keeps its own value.
INLINE int shuffle_limit(u32 c) { return int((host_thread->lane & (c >> 8)) | (c & 31u & ~(c >> 8))); }
INLINE u32 shuffle_from(u32 v, int source, bool in_range) { return host_shuffle(v, in_range ? source : int(host_thread->lane)); }
INLINE u32 SHUFFLE_XOR(u32 v, u32 m, u32 c = 31u) { int j = int(host_thread->lane ^ (m & 31u)); return shuffle_from(v, j, j <= shuffle_limit(c)); }
INLINE u32 BROADCAST(u32 v, u32 lane, u32 c = 31u) { int j = int((host_thread->lane & (c >> 8)) | (lane & 31u & ~(c >> 8))); return shuffle_from(v, j, j <= shuffle_limit(c)); }
INLINE u32 SHUFFLE_UP(u32 v, u32 n, u32 c) { int j = int(host_thread->lane) - int(n & 31u); return shuffle_from(v, j, j >= shuffle_limit(c)); }
INLINE u32 SHUFFLE_DOWN(u32 v, u32 n, u32 c) { int j = int(host_thread->lane) + int(n & 31u); return shuffle_from(v, j, j <= shuffle_limit(c)); }
INLINE u32 BALLOT(bool p) { return host_ballot(p); }

INLINE u32 RAW_SHL(u32 a, u32 n) { return n > 31 ? 0 : a << n; }
INLINE u32 RAW_SHR_U(u32 a, u32 n) { return n > 31 ? 0 : a >> n; }
INLINE i32 RAW_SHR_S(i32 a, u32 n) { return a >> (n > 31 ? 31 : n); }
INLINE u64 RAW_SHL64(u64 a, u32 n) { return n > 63 ? 0 : a << n; }
INLINE i64 RAW_SHR_S64(i64 a, u32 n) { return a >> (n > 63 ? 63 : n); }
INLINE f32 RAW_ADD_SAT(f32 a, f32 b) { f32 r = a + b; return !(r > 0) ? 0 : r > 1 ? 1 : r; }
INLINE u32 RAW_LTU(f32 a, f32 b) { return a != a || b != b || a < b ? ~0u : 0; }
INLINE i32 RAW_F2I(f32 a) { return a != a ? 0 : a >= 2147483648.f ? 0x7fffffff : a < -2147483648.f ? (i32)0x80000000 : (i32)a; }
INLINE u32 RAW_F2U(f32 a) { f32 q = __builtin_rintf(a); return a != a || q <= 0 ? 0 : q >= 4294967296.f ? ~0u : (u32)q; }
INLINE i64 RAW_F2L(f32 a) {
  f32 q = __builtin_floorf(a);
  return a != a || q < -9223372036854775808.f ? (i64)(1ull << 63) : q >= 9223372036854775808.f ? 0x7fffffffffffffffll : (i64)q;
}
INLINE f32 RAW_L2F(i64 a) { return (f32)a; }
INLINE u32 RAW_BFE(i32 a, u32 position, u32 length) {
  position &= 255, length &= 255;
  if (!length) return 0;
  u32 top = position + length - 1, sign = (u32)a >> (top > 31 ? 31 : top) & 1, r = 0;
  for (u32 i = 0; i < 32; i++) r |= ((i < length && position + i <= 31) ? ((u32)a >> (position + i) & 1) : sign) << i;
  return r;
}
INLINE u32 RAW_SHF(u32 a, u32 b, u32 n) { return (u32)((((u64)b << 32) | a) << (n > 32 ? 32 : n) >> 32); }

template <class T>
T host_update(T* p, T v) { T old = *p; *p = v; return old; }
#define ATOMIC_ADD(p, v) host_update(p, (__typeof__(*(p)))(*(p) + (v)))
#define ATOMIC_XOR(p, v) host_update(p, (__typeof__(*(p)))(*(p) ^ (v)))
#define ATOMIC_OR(p, v) host_update(p, (__typeof__(*(p)))(*(p) | (v)))
#define ATOMIC_MAX(p, v) host_update(p, (u32)(*(p) > (u32)(v) ? *(p) : (u32)(v)))
#define ATOMIC_MIN(p, v) host_update(p, (u32)(*(p) < (u32)(v) ? *(p) : (u32)(v)))

// Kernels are called with a packed parameter block, as in PTX.
template <class... A>
void host_call(void (*kernel)(A...), const u8* at) {
  struct Call {
    void (*kernel)(A...);
    Call(void (*k)(A...), A... a) { k(a...); }
  } call{kernel, next_parameter<A>(at)...};  // braces fix the order of evaluation
  (void)call;
}
#define EXPORT(kernel) extern "C" void call_##kernel(const u8* parameters) { host_call(kernel, parameters); }

#endif  // ---- both -------------------------------------------------------------------------------------------------------------------------------

// Division and conversion with the results that the engine promises where C++ promises nothing.
template <class T> INLINE T DIVU(T a, T b) { return b == 0 ? (T) ~(T)0 : (T)(a / b); }
template <class T> INLINE T REMU(T a, T b) { return b == 0 ? a : (T)(a % b); }
template <class T> INLINE T DIVS(T a, T b) { return b == 0 ? (T)-1 : b == (T)-1 ? (T)(0 - (u64)a) : (T)(a / b); }
template <class T> INLINE T REMS(T a, T b) { return b == 0 ? a : b == (T)-1 ? (T)0 : (T)(a % b); }
INLINE i32 F2I(f64 x) { return x != x ? 0 : x >= 2147483647.0 ? 2147483647 : x <= -2147483648.0 ? (i32)0x80000000 : (i32)x; }
INLINE i64 F2L(f64 x) { return x != x ? 0 : x >= 9223372036854774784.0 ? 0x7ffffffffffffc00ll : x <= -9223372036854775808.0 ? (i64)(1ull << 63) : (i64)x; }
