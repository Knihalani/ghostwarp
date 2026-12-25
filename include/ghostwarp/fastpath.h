/* fastpath.h - the launch fast path, inlined into compiler-generated device stubs. FROZEN CONTRACT.
 *
 * Included by the CUDA toolkit headers (module cuda), implemented by the runtime (module runtime), mirrored by the JIT's inline entries (module jit)
 * and by nothing else. Plain data only. This code is compiled into user programs, so it cannot be fixed later: keep it small.
 *
 * A host thread is in one of two modes:
 *   immediate  the launch is a function call: find the plan in a per-thread cache, jump to its inline entry. The entry may decline.
 *   recording  the runtime predicted the coming launch stream (same kernels, shapes and streams, parameters advancing by constant strides). A
 *              matching launch costs one compare, one add and one store to `count`; nothing runs yet.
 * Whatever does not fit falls into gwLaunchStub(), which is always correct on its own: the fast path is an optimisation that a host program may omit.
 *
 * Who owns what. jit fills grid, block and `entry` of a gwFastPlan and replaces `entry` when better code arrives. The runtime sets `key` and `id` when it
 * publishes the plan, and owns the caches, gwTls and gwExpect. One kernel belongs to one stub: the first stub that launches it. Launches through another
 * stub of the same kernel take the slow path.
 *
 * Who runs recorded launches: any thread that leads (rt::Lead). The recording thread publishes only the monotone counter; the trace is immutable while
 * active.
 *
 * Invariant kept by the runtime. imm_left > 0 implies: the operation log is empty, no error is sticky, no other host thread has submitted since the last
 * hand-over (gw_multi == 0), and rt::Ledger::idle(). Enqueueing an operation or recording a fault sets the calling thread's imm_left to 0. Immediate
 * launches do not announce their writes; before the runtime does anything that depends on versions it calls Ledger::note_unknown() if immediate launches
 * may have happened since the last time. A thread that enters a gwParallelFor body, a gwNativeFn or a host function runs it with imm_left == 0, so a launch
 * made there reaches gwLaunchStub, which refuses it.
 *
 * Several host threads. A second submitting thread sets gw_multi, runs membarrier(), waits for busy == 0, and only then submits. This is revocable: when
 * about 1000 submissions in a row came from one thread and the log is empty, the runtime takes the lead, clears gw_multi and gives that thread a new
 * imm_left. The others have imm_left == 0 and pass through the slow path, which starts over.
 *
 * Faults: a memory fault inside an immediate launch has no frame to unwind to. The runtime's handler prints the kernel, the address and the plan, then lets
 * the process die. GW_CHECK=1 disables this path, which turns the same fault into a sticky GW_ERROR_ILLEGAL_ADDRESS.
 */
#ifndef GHOSTWARP_FASTPATH_H
#define GHOSTWARP_FASTPATH_H

#include "ghostwarp.h"

#ifdef __cplusplus
extern "C" {
#endif

struct gwFastPlan;
/* The whole grid on the calling thread, parameters read through args (cudaLaunchKernel form), shape read from the plan unless the code was specialised.
 * Returns 1 if the launch has been done, 0 if nothing has happened and the slow path must be taken. The entry decides that itself, before its first side
 * effect: it declines when the work is too much for one thread (the cost depends on the parameters) or when a condition its code relies on (aliasing,
 * constants, alignment) does not hold. Nobody checks for it.
 * It is called straight from user code. So it saves MXCSR, loads the mode of its kernel if the control bits differ, and restores it; kernels without
 * floating-point instructions omit that. It has no worker context: it uses no shared, frame or scratch memory and cannot trap, assert or print.
 * jit::CompileSpec::entries lists when a back end may emit one. */
typedef int (*gwInlineEntry)(void* const* args, const struct gwFastPlan* plan);

/* First member of gw::jit::LaunchPlan. Offsets are part of the ABI; generated code reads bytes 8..31. */
typedef struct gwFastPlan {
  const void* key;                       /*  0: host stub address; set once, before the plan is published */
  uint64_t grid_xy, block_xy;            /*  8: x | y << 32 */
  uint32_t grid_z, block_z;              /* 24 */
  gwInlineEntry entry;                   /* 32: best code so far, replaced atomically. Never null in a published plan */
  uint32_t flags, id;                    /* 40: flags are 0 */
} gwFastPlan;

/* "The next launch will look exactly like this." Parameters are compared as the packed block of gwFunctionGetParams, padding zeroed, cut into 8-byte words.
 * Iteration i has word w == first[w] + i * stride[w] in 64-bit arithmetic: a carry between two narrow parameters in one word is part of the definition. */
#define GW_FAST_WORDS 16                 /* launches with more than 128 bytes of parameters are not recorded */
typedef struct gwExpect {
  uint64_t next[GW_FAST_WORDS], stride[GW_FAST_WORDS];  /* words from nwords on are 0 */
  const void* key; uint64_t grid_xy, block_xy; uint32_t grid_z, block_z;
  gwStream stream;
  struct gwExpect* link;                 /* the launch after this one */
  uint64_t nwords;
} __attribute__((aligned(64))) gwExpect;

/* Kept under 192 bytes: initial-exec TLS of a dlopen()ed library must fit glibc's small static-TLS surplus. */
typedef struct gwTls {
  gwExpect* cur;                         /* never null; an entry that matches nothing unless recording */
  int64_t imm_left;                      /* > 0: run the next launches at once without consulting the recorder */
  int64_t sync_refill;                   /* a device sync promises at least this many immediate launches */
  uint64_t count;                        /* launches recorded since thread start; read by other threads */
  const gwFastPlan* const* cache;        /* 256 entries, 2-way: slots h and h ^ 1. No entry is null: an empty one matches nothing */
  uint32_t busy;                         /* this thread is inside an unlocked immediate launch */
  uint32_t lazy;                         /* a sync has nothing to show (GW_LAZY_SYNC=1 and only device memory pending) */
  uint64_t grid_xy; uint32_t grid_z, p0; /* pushed call configuration; reloaded with the width it was stored with */
  uint64_t block_xy; uint32_t block_z, p1;
  size_t shared; gwStream stream;
} __attribute__((aligned(64))) gwTls;

extern GW_API __thread gwTls gw_tls __attribute__((tls_model("initial-exec")));
extern GW_API int gw_multi;              /* more than one host thread launches: every launch takes the slow path */
extern GW_API int gw_recording;          /* host threads currently recording */
GW_API gwResult gwSyncSlow(void);        /* gwDeviceSync, reached from gw_fast_sync */

#define GW_AI static inline __attribute__((always_inline, unused))

GW_AI uint64_t gw_xy(gwDim3 d) { return (uint64_t)d.y << 32 | d.x; }

/* Folds to `key * constant + constant` when the call site passes literal sizes. */
GW_AI uint32_t gw_fast_hash(const void* key, uint64_t gxy, uint64_t bxy) {
  return (uint32_t)(((uint64_t)(uintptr_t)key * 0xD6E8FEB86659FD93ull + gxy * 0x9E3779B97F4A7C15ull + bxy * 0xC2B2AE3D27D4EB4Full) >> 56);
}

GW_AI void gw_fast_push(gwDim3 g, gwDim3 b, size_t shared, gwStream s) {
  gwTls* t = &gw_tls;
  t->grid_xy = gw_xy(g); t->grid_z = g.z; t->block_xy = gw_xy(b); t->block_z = b.z; t->shared = shared; t->stream = s;
}
GW_AI void gw_fast_pop(gwDim3* g, gwDim3* b, size_t* shared, gwStream* s) {
  gwTls* t = &gw_tls; uint64_t x = t->grid_xy, y = t->block_xy;
  __builtin_memcpy((void*)g, &x, 8); g->z = t->grid_z; __builtin_memcpy((void*)b, &y, 8); b->z = t->block_z;
  *shared = t->shared; *s = t->stream;
}

/* 0 if kernel and shape are the same. */
GW_AI uint64_t gw_fast_differs(const void* key, uint64_t gxy, uint64_t bxy, uint32_t gz, uint32_t bz, const void* pkey, uint64_t pgxy, uint64_t pbxy,
                               uint32_t pgz, uint32_t pbz) {
  return ((uint64_t)(uintptr_t)key ^ (uint64_t)(uintptr_t)pkey) | (gxy ^ pgxy) | (bxy ^ pbxy) | (gz ^ pgz) | (bz ^ pbz);
}

/* Immediate launch. Returns 0 if another path must be taken; then nothing has happened. Only for launches without dynamic shared memory. The stream is
 * irrelevant: running every launch at launch time satisfies every stream order.
 * `busy` pairs with membarrier() in the runtime when a second launching thread shows up (biased locking). */
GW_AI int gw_fast_immediate(const void* key, gwDim3 g, gwDim3 b, void* const* args) {
  gwTls* t = &gw_tls;
  const uint64_t gxy = gw_xy(g), bxy = gw_xy(b);
  const uint32_t h = gw_fast_hash(key, gxy, bxy);
  const gwFastPlan* p;
  int done = 0;
  if (__builtin_expect(t->imm_left <= 0, 0)) return 0;
  p = t->cache[h];
  if (__builtin_expect(gw_fast_differs(key, gxy, bxy, g.z, b.z, p->key, p->grid_xy, p->block_xy, p->grid_z, p->block_z) != 0, 0)) {
    p = t->cache[h ^ 1u];
    if (gw_fast_differs(key, gxy, bxy, g.z, b.z, p->key, p->grid_xy, p->block_xy, p->grid_z, p->block_z) != 0) return 0;
  }
  __atomic_store_n(&t->busy, 1u, __ATOMIC_RELAXED);
  __asm__ volatile("" ::: "memory");
  if (__builtin_expect(!__atomic_load_n(&gw_multi, __ATOMIC_ACQUIRE), 1)) {
    done = __atomic_load_n(&p->entry, __ATOMIC_ACQUIRE)(args, p);
    t->imm_left -= done;
  }
  __atomic_store_n(&t->busy, 0u, __ATOMIC_RELEASE);
  return done;
}

/* Recorded launch. image: the packed parameter block, padding zeroed, as nwords 8-byte words. Returns 0 if the launch is not the predicted one; then
 * nothing has happened. With constant nwords the loops unroll. Only for launches without dynamic shared memory. */
GW_AI int gw_fast_recorded(const void* key, gwDim3 g, gwDim3 b, const uint64_t* image, uint32_t nwords, gwStream s) {
  gwTls* t = &gw_tls;
  gwExpect* e = t->cur;
  uint64_t differs;
  uint32_t i;
  if (nwords > GW_FAST_WORDS) return 0;
  differs = gw_fast_differs(key, gw_xy(g), gw_xy(b), g.z, b.z, e->key, e->grid_xy, e->block_xy, e->grid_z, e->block_z);
  differs |= (nwords ^ e->nwords) | ((uint64_t)(uintptr_t)s ^ (uint64_t)(uintptr_t)e->stream);
  for (i = 0; i < nwords; i++) differs |= image[i] ^ e->next[i];
  if (__builtin_expect(differs != 0, 0)) return 0;
  for (i = 0; i < nwords; i++) e->next[i] += e->stride[i];
  t->cur = e->link;
  __atomic_store_n(&t->count, t->count + 1, __ATOMIC_RELEASE);
  return 1;
}

/* What a device stub does. */
GW_AI gwResult gw_fast_launch(const void* key, gwDim3 g, gwDim3 b, size_t shared, void* const* args, const uint64_t* image, uint32_t nwords, gwStream s) {
  if (shared == 0 && (gw_fast_immediate(key, g, b, args) || gw_fast_recorded(key, g, b, image, nwords, s))) return GW_OK;
  if (shared > 0xffffffffu) return GW_ERROR_INVALID_CONFIGURATION;
  return gwLaunchStub(key, g, b, (uint32_t)shared, args, s);
}

GW_AI gwResult gw_fast_sync(void) {
  gwTls* t = &gw_tls;
  if (t->lazy) return GW_OK;
  if (__builtin_expect(t->imm_left <= 0 || __atomic_load_n(&gw_recording, __ATOMIC_ACQUIRE) != 0 || __atomic_load_n(&gw_multi, __ATOMIC_ACQUIRE) != 0, 0)) {
    return gwSyncSlow();
  }
  if (t->imm_left < t->sync_refill) t->imm_left = t->sync_refill;
  return GW_OK;
}

#ifdef __cplusplus
}
static_assert(sizeof(gwFastPlan) == 48 && offsetof(gwFastPlan, entry) == 32, "gwFastPlan layout is ABI");
static_assert(offsetof(gwExpect, key) == 256 && sizeof(gwExpect) == 320, "gwExpect layout is ABI");
static_assert(sizeof(gwTls) <= 192, "gwTls must stay small");
#endif
#endif
