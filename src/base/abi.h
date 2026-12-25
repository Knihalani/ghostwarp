// abi.h - the binary interface between generated machine code and the engine. FROZEN CONTRACT.
// Written by the back ends (field offsets come from offsetof), read by the runtime and the planner. Any change is an ABI change
// and must bump GW_CODE_ABI, which is part of every disk-cache key.
#pragma once
#include <cstddef>
#include <cstdint>

#include "base/types.h"

namespace gw {

inline constexpr uint32_t GW_CODE_ABI = 2;

// One launch as generated code sees it. Immutable while the launch runs; shared by all workers.
struct GwLaunch {
  const void* params = nullptr;      //  0: packed parameters, 64-byte aligned, >= 64 readable bytes after the end
  uint32_t grid[3] = {1, 1, 1};      //  8
  uint32_t block[3] = {1, 1, 1};     // 20
  uint64_t nblocks = 1;              // 32
  uint32_t threads_per_block = 1;    // 40
  uint32_t shared_bytes = 0;         // 44: static + dynamic, as given to gw.sharedsize
  uint32_t dynamic_shared = 0;       // 48: offset of dynamic shared memory
  uint32_t flags = 0;                // 52: GW_LAUNCH_*
  uint64_t grid_id = 0;              // 56: value of %gridid
  const void* plan = nullptr;        // 64: gw::jit::LaunchPlan of the launch; used by thunks and diagnostics only
  void* user = nullptr;              // 72: for the planner action that built this record; generated code ignores it
};
static_assert(offsetof(GwLaunch, grid) == 8 && offsetof(GwLaunch, nblocks) == 32 && offsetof(GwLaunch, dynamic_shared) == 48 &&
              offsetof(GwLaunch, plan) == 64 && sizeof(GwLaunch) == 80);

enum : uint32_t {
  GW_LAUNCH_NT_STORES = 1,           // hint: outputs are far larger than L2 and not read back soon. Only variants compiled with spec.nt obey;
                                     // the caller of the entry issues sfence, never the code itself
};

// Per-worker memory. One per slot, never shared between running workers, valid for the whole process.
struct WorkerCtx {
  char* shared = nullptr;            //  0: shared memory of the block being run, 64-byte aligned. Contents unspecified at block start
  char* frame = nullptr;             //  8: spill contexts, private memory, lane state: CodeTraits::frame_bytes() in jit/backend.h. Unspecified contents
  char* scratch = nullptr;           // 16: planner temporaries and library packing buffers. Generated kernels must not touch it
  uint32_t slot = 0;                 // 24
  uint32_t reserved0 = 0;            // 28
  size_t shared_cap = 0, frame_cap = 0, scratch_cap = 0;  // 32: shared >= the launch's shared_bytes, scratch >= 1 MB + 8 KB (see rt::reserve_worker_memory)
  struct StoreLog* log = nullptr;    // 56: only for LogBlocks entries
  uint64_t reserved1[8] = {};        // 64
};
static_assert(offsetof(WorkerCtx, slot) == 24 && offsetof(WorkerCtx, shared_cap) == 32 && offsetof(WorkerCtx, log) == 56 && sizeof(WorkerCtx) == 128);

// ---- entry points ---------------------------------------------------------------------------------------------------------
//
// Common rules. An entry runs on the calling thread and starts within tens of nanoseconds. It takes no lock, calls nothing but the
// runtime symbols below and the math library, leaves MXCSR as it found it (the caller has set LaunchPlan::mxcsr), does not
// execute sfence, and may be unwound by longjmp at any instruction that touches memory: it must not hold resources. It touches no byte that the
// program does not access. Guards have been checked by the engine before the call.
// Alignment of buffers, shared memory size and box bounds is never assumed beyond what is written here.
// The inline entry of fastpath.h is the exception to all this: it is called from user code, handles MXCSR and guards itself, and may decline.

// Blocks [begin, end) in the linear order of types.h. Mandatory: every variant has it, for every kernel.
using GwBlocksFn = void (*)(const GwLaunch*, WorkerCtx*, uint64_t block_begin, uint64_t block_end);

// Exactly the threads of a box of global ids, on arbitrary bounds, box edges and block edges being unrelated. Legal for free_iteration_space() kernels: tid and
// ctaid follow from the global id and GwLaunch::block; ntid and nctaid are GwLaunch::block and grid, never the size of the box. A back end that
// handles a kernel must provide it if the kernel is also gid_only; otherwise (tid costs a division) it may leave it out.
struct GwBox { uint32_t lo[3], hi[3]; };
using GwBoxFn = void (*)(const GwLaunch*, WorkerCtx*, const GwBox*);

// An arbitrary list of threads, given as global linear thread indices. Only for free_iteration_space() kernels. The list has no
// duplicates; the entry may run its members in any order.
using GwThreadsFn = void (*)(const GwLaunch*, WorkerCtx*, const uint64_t* threads, uint64_t n);

// Like GwBlocksFn, but global-memory stores are appended to ctx->log instead of being performed, and loads see memory without them.
// Used to check a rewritten launch against the original without disturbing memory. No entry if the kernel uses device atomics or reads its
// own stores.
using GwLogBlocksFn = GwBlocksFn;
struct StoreLog {
  struct Rec { uintptr_t addr; uint32_t size, block; uint8_t bytes[16]; };  // wider stores are split; block = index relative to block_begin
  Rec* rec; uint64_t n, cap;         // when n == cap the entry keeps counting n and drops records
};

// ---- symbols that generated code may call (resolved by the JIT, implemented by the runtime in src/runtime/rtcalls.cpp) ------------
extern "C" {
// End the launch with a sticky error. Does not return: it unwinds to the worker loop. code is a gwResult.
[[noreturn]] void gw_rt_trap(const GwLaunch*, WorkerCtx*, uint32_t code, uint64_t thread);
[[noreturn]] void gw_rt_assert(const char* message, const char* file, uint32_t line, const char* function);
// Called in loops of may_spin kernels after a bounded number of fruitless iterations, by the block's OS thread: gives way to other OS threads, and unwinds
// like gw_rt_trap if the region has already failed elsewhere (the thread waited for may be gone).
void gw_rt_spin(const GwLaunch*, WorkerCtx*);
// CUDA vprintf semantics on the packed argument buffer. Output of one call is never interleaved with another. Returns the argument count, -1 on error.
int gw_rt_vprintf(const char* format, const void* args);
void* gw_rt_malloc(size_t);          // device heap; null when exhausted
void gw_rt_free(void*);
uint64_t gw_rt_clock64();            // monotone cycle counter for %clock64
uint64_t gw_rt_globaltimer();        // nanoseconds
}

}  // namespace gw
