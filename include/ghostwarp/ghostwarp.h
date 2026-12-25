/* ghostwarp.h - public C API of libghostwarp.so. FROZEN CONTRACT (docs/ARCHITECTURE.md section 3).
 *
 * This is the only interface that Python, the CUDA shim, gwrun and the benchmarks may use to reach the engine.
 * It is a CUDA-shaped API plus what CUDA cannot express: exact-extent launches, asynchronous frees, epochs, native
 * operations ordered with launches, named accuracy contracts, and reports that say how a launch was really executed.
 *
 * Conventions that hold for every function unless its comment says otherwise:
 *   - Returns gwResult. GW_OK is 0. Values below 10000 are numerically equal to the cudaError_t with the same meaning.
 *   - Thread-safe. Calls made by one host thread take effect in program order; calls made by several threads take
 *     effect in some order consistent with each thread's order.
 *   - Lazy initialisation: the first call starts the pool. No gwInit needed. fork(): the child may use the API only if
 *     the parent had not used it, otherwise every call returns GW_ERROR_NOT_INITIALIZED.
 *   - "Asynchronous" means: ordered in a stream, may run later, arguments are copied before the call returns, and
 *     execution errors are sticky: they are returned by the next synchronising call and by every call after it until
 *     gwResetErrors(). Submission errors (bad arguments) are returned at once and are not sticky.
 *   - Output pointers are written only on success.
 *   - Code that ghostwarp itself is running (a gwParallelFor body, a gwNativeFn, a gwLaunchHostFunc callback) must not launch, copy,
 *     allocate streams or events, or synchronise: those calls return GW_ERROR_NOT_PERMITTED and do nothing.
 *   - Strings are UTF-8, NUL-terminated and copied.
 */
#ifndef GHOSTWARP_GHOSTWARP_H
#define GHOSTWARP_GHOSTWARP_H

#include <stddef.h>
#include <stdint.h>

#define GW_VERSION_MAJOR 0
#define GW_VERSION_MINOR 1
#define GW_VERSION_PATCH 0
#define GW_VERSION (GW_VERSION_MAJOR * 10000 + GW_VERSION_MINOR * 100 + GW_VERSION_PATCH)

#if defined(__GNUC__)
#define GW_API __attribute__((visibility("default")))
#else
#define GW_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- results ---------------------------------------------------------------------------------------------------- */

typedef enum gwResult {
  GW_OK = 0,
  GW_ERROR_INVALID_VALUE = 1,
  GW_ERROR_OUT_OF_MEMORY = 2,          /* over GW_MEM_LIMIT, or the kernel refused memory */
  GW_ERROR_NOT_INITIALIZED = 3,
  GW_ERROR_INVALID_CONFIGURATION = 9,  /* zero dimension, block larger than 1024 threads, shared memory over 64 MB */
  GW_ERROR_INVALID_DEVICE_FUNCTION = 98, /* host stub never registered */
  GW_ERROR_INVALID_DEVICE = 101,
  GW_ERROR_INVALID_IMAGE = 200,        /* not PTX, not a fat binary, not device bitcode */
  GW_ERROR_INVALID_PTX = 218,          /* syntax or semantic error; gwGetLastErrorDetail has the line */
  GW_ERROR_FILE_NOT_FOUND = 301,
  GW_ERROR_INVALID_HANDLE = 400,
  GW_ERROR_NOT_FOUND = 500,            /* no kernel or variable of that name */
  GW_ERROR_NOT_READY = 600,            /* gwStreamQuery / gwEventQuery: still running. Not an error, never sticky */
  GW_ERROR_ILLEGAL_ADDRESS = 700,      /* a kernel touched unmapped memory */
  GW_ERROR_ASSERT = 710,               /* device-side assert */
  GW_ERROR_LAUNCH_FAILURE = 719,       /* trap, barrier divergence deadlock, recursion too deep */
  GW_ERROR_NOT_PERMITTED = 800,        /* called from inside a parallel region, a host function or a native operation */
  GW_ERROR_NOT_SUPPORTED = 801,        /* the construct is known and deliberately not implemented */
  GW_ERROR_UNKNOWN = 999,
  GW_ERROR_NOT_IMPLEMENTED = 10001,    /* skeleton stub. Must not be returned by a finished module */
  GW_ERROR_COMPILE = 10002,            /* a back end failed; the engine falls back, so callers see it only via GW_STRICT=1 */
  GW_ERROR_CONTRACT = 10003            /* asked for a library operation that the active accuracy contract does not permit */
} gwResult;

/* Static string, never NULL. */
GW_API const char* gwErrorName(gwResult r);
GW_API const char* gwErrorString(gwResult r);
/* Detail of the last error returned to the calling thread (PTX line, faulting address, kernel name). Writes at most n bytes
 * including the NUL, and returns the length the full text has. Empty text if there is none. */
GW_API size_t gwGetLastErrorDetail(char* buf, size_t n);
/* First sticky execution error of the device, or GW_OK. Does not wait and does not clear. */
GW_API gwResult gwPeekError(void);
/* Waits for all work, then clears sticky errors. Buffers written by failed or skipped launches have unspecified contents. */
GW_API gwResult gwResetErrors(void);

/* ---- basic types ------------------------------------------------------------------------------------------------ */

typedef struct gwDim3 { uint32_t x, y, z; } gwDim3;
typedef struct gwModule_st* gwModule;
typedef struct gwFunction_st* gwFunction; /* owned by its module; never freed by the caller */
typedef struct gwStream_st* gwStream;     /* NULL is the default stream */
typedef struct gwEvent_st* gwEvent;

/* ---- accuracy contracts ------------------------------------------------------------------------------------------
 * EXACT is the default and means: the result is one that a conforming GPU could have produced for this PTX, and for
 * programs without data races and without floating-point atomics it is bit-identical to running every thread one after
 * another. Each bit relaxes one named thing. A relaxed algorithm runs only if its bit is set, and the launch report says
 * which bits were actually USED, not merely allowed. */
enum {
  GW_CONTRACT_EXACT = 0,
  GW_CONTRACT_FMA = 1 << 0,           /* fuse unmarked mul+add. Fixed when the kernel is first compiled */
  GW_CONTRACT_APPROX_MATH = 1 << 1,   /* math functions within the error bounds of the CUDA programming guide rather than ours */
  GW_CONTRACT_FP32_FAITHFUL = 1 << 2, /* fp32 GEMM through split int8/bf16 products: normwise error like an fp32 GEMM, but not the same bits */
  GW_CONTRACT_REASSOC = 1 << 3,       /* floating-point sums may be re-associated */
  GW_CONTRACT_BF16 = 1 << 4,          /* fp32 operands rounded to bf16 */
  GW_CONTRACT_SPECTRAL = 1 << 5,      /* convolutions and time stepping through FFTs */
  GW_CONTRACT_ALGEBRAIC = 1 << 6,     /* identities of real arithmetic: moving sums, separable filters, Strassen, matrix powers */
  GW_CONTRACT_TOLERANCE = 1 << 7,     /* controlled approximation with an error estimate, for example n-body far fields */
  GW_CONTRACT_FTZ = 1 << 8,           /* fp32 denormals count as zero, also where the PTX does not say .ftz. Kernels that use fp64 ignore it.
                                       * Denormals cost about 100x per operation on this kind of CPU, unlike on a GPU: GW_REPORT_DENORMALS */
  GW_CONTRACT_ALL = 0x1ff,
  GW_CONTRACT_INHERIT = (int)0x80000000 /* per-launch value meaning "use the function's, else the process's" */
};
/* Process default for functions created afterwards; initial value from GW_CONTRACT. */
GW_API gwResult gwSetContract(uint32_t bits);
GW_API uint32_t gwGetContract(void);
/* Applies to launches submitted afterwards, never to earlier ones. The FMA bit is fixed when the module is loaded: changing it gives
 * GW_ERROR_INVALID_VALUE. */
GW_API gwResult gwFunctionSetContract(gwFunction f, uint32_t bits);

/* ---- device ------------------------------------------------------------------------------------------------------ */

typedef struct gwDeviceInfo {
  uint32_t struct_size;      /* caller sets sizeof(gwDeviceInfo) */
  char name[64];             /* "ghostwarp AVX-512+AMX x4" */
  uint32_t cores, warp_width /* always 32 */, simd_bits;
  uint32_t has_amx, has_avx512, has_avx512_fp16;
  uint64_t mem_total, mem_free, l2_bytes, l3_bytes;
} gwDeviceInfo;
GW_API gwResult gwDeviceGetInfo(gwDeviceInfo* out);

/* ---- memory ------------------------------------------------------------------------------------------------------
 * Device memory is ordinary process memory: kernels, native operations and gwHostAccess users see the same pointers.
 *
 * When operations run. Work on GW_MEM_DEVICE and GW_MEM_MANAGED memory may be deferred. An operation that WRITES GW_MEM_HOST memory starts at
 * once, because the host may be polling it. One that only reads GW_MEM_HOST memory may be deferred: the host must not change its input before
 * the operation has completed. */
enum {
  GW_MEM_DEVICE = 0,  /* cudaMalloc: the host looks only through copies or gwHostAccess */
  GW_MEM_HOST = 1,    /* cudaMallocHost and registered memory: the host may read or write it at any time */
  GW_MEM_MANAGED = 2, /* cudaMallocManaged: the host may read or write after a synchronising call, until the next submission that uses it */
  GW_MEM_ZERO = 16    /* contents are zero; otherwise unspecified (a pattern under GW_GUARD=1) */
};
enum { GW_READ = 1, GW_WRITE = 2, GW_READ_WRITE = 3, GW_HOST_KEEP = 4 };

/* Aligned to at least 256 bytes. Bytes past the end belong to nobody and must not be touched, not even read. bytes == 0 gives NULL and GW_OK. */
GW_API gwResult gwMemAlloc(void** out, size_t bytes, uint32_t flags);
/* Ordered after all work submitted so far, on any stream, and does not wait. free(NULL) is a no-op. */
GW_API gwResult gwMemFreeAsync(void* p, gwStream s);
GW_API gwResult gwMemFree(void* p);           /* gwMemFreeAsync on the default stream, plus an immediate check of the pointer */
GW_API gwResult gwMemGetRange(const void* p, void** base, size_t* bytes); /* allocation containing p */
GW_API gwResult gwMemGetInfo(uint64_t* free_bytes, uint64_t* total_bytes);
/* Make foreign memory known (pinned registration, imported arrays). It is treated as GW_MEM_HOST. Registrations are counted: the same or
 * overlapping memory may be registered several times, and counts as one allocation, the union, until the last registration is gone. */
GW_API gwResult gwMemRegister(void* p, size_t bytes);
/* p: exactly as registered. Waits for the work that uses it. */
GW_API gwResult gwMemUnregister(void* p);
/* Ordered like gwMemFreeAsync, does not wait. The memory must stay valid until the operation has completed (gwStreamEpoch). */
GW_API gwResult gwMemUnregisterAsync(void* p, gwStream s);

/* Copies and fills. Asynchronous unless `s` is GW_STREAM_BLOCKING. Ranges must not overlap.
 * Host memory that is neither allocated nor registered here is never touched after the call has returned:
 *   source       read before the call returns. Copied at once if nothing is pending, else staged if it has at most 64 KB, else the call waits
 *   destination  written before the call returns */
#define GW_STREAM_BLOCKING ((gwStream)(uintptr_t)~(uintptr_t)0) /* default stream, then wait for this operation */
GW_API gwResult gwMemcpy(void* dst, const void* src, size_t bytes, gwStream s);
/* As above, but src may be reused on return whatever memory it is, and completion is not awaited: cudaMemcpy host to device, cudaMemcpyToSymbol. */
GW_API gwResult gwMemcpyFromHost(void* dst, const void* src, size_t bytes, gwStream s);
GW_API gwResult gwMemcpy2D(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, gwStream s);
GW_API gwResult gwMemset(void* dst, uint32_t value, uint32_t value_bytes /* 1, 2 or 4 */, size_t count, gwStream s);

/* Waits until the host may read (GW_READ) or read and write (GW_READ_WRITE) [p, p+bytes), and no longer than that needs. The permission ends when
 * the program submits the next operation that touches the range.
 * | GW_HOST_KEEP: the host keeps the pointer, for example as a NumPy or DLPack view. From then on, until it is freed, the whole allocation behaves
 * like GW_MEM_MANAGED, and the engine remembers nothing about its contents between operations. */
GW_API gwResult gwHostAccess(void* p, size_t bytes, uint32_t mode);

/* ---- streams and events ----------------------------------------------------------------------------------------- */

GW_API gwResult gwStreamCreate(gwStream* out);
GW_API gwResult gwStreamDestroy(gwStream s);  /* returns at once; submitted work still completes */
GW_API gwResult gwStreamFlush(gwStream s);    /* start deferred work now, do not wait */
GW_API gwResult gwStreamSync(gwStream s);
GW_API gwResult gwStreamQuery(gwStream s);    /* GW_OK or GW_ERROR_NOT_READY; also flushes */
GW_API gwResult gwDeviceSync(void);
/* Monotone counters: operation n of the stream has finished when *completed >= n. Never waits, never flushes. */
GW_API gwResult gwStreamEpoch(gwStream s, uint64_t* submitted, uint64_t* completed);
GW_API gwResult gwStreamWaitEvent(gwStream s, gwEvent e);
/* fn runs once, after everything submitted before it and before anything submitted after it to s, on any thread: a ghostwarp worker, or a host
 * thread that is waiting in a gw call. As with cudaLaunchHostFunc it must not call the API: everything except gwPeekError, gwErrorName and
 * gwErrorString returns GW_ERROR_NOT_PERMITTED. It may take locks that other host threads hold while they launch: no engine lock is held. */
GW_API gwResult gwLaunchHostFunc(gwStream s, void (*fn)(void*), void* user);

enum { GW_EVENT_DEFAULT = 0, GW_EVENT_NO_TIMING = 1 };
/* Events without GW_EVENT_NO_TIMING are fusion fences: launches on both sides of one are not merged. */
GW_API gwResult gwEventCreate(gwEvent* out, uint32_t flags);
GW_API gwResult gwEventDestroy(gwEvent e);
GW_API gwResult gwEventRecord(gwEvent e, gwStream s);
GW_API gwResult gwEventQuery(gwEvent e);
GW_API gwResult gwEventSync(gwEvent e);
GW_API gwResult gwEventElapsedNs(gwEvent start, gwEvent end, uint64_t* ns);

/* ---- modules and functions --------------------------------------------------------------------------------------- */

typedef struct gwModuleOptions {
  uint32_t struct_size;
  uint32_t contract;         /* GW_CONTRACT_INHERIT: process default */
  uint32_t eager;            /* 1: parse and check now. 0: errors may appear at gwModuleGetFunction */
} gwModuleOptions;
/* image: PTX text (NUL-terminated or `bytes` long), a CUDA fat binary, or LLVM bitcode for nvptx64. Copied.
 * Several PTX images can be linked into one module. opts may be NULL. */
GW_API gwResult gwModuleLoadData(gwModule* out, const void* image, size_t bytes, const gwModuleOptions* opts);
GW_API gwResult gwModuleLinkData(gwModule* out, const void* const* images, const size_t* bytes, uint32_t n, const gwModuleOptions* opts);
GW_API gwResult gwModuleUnload(gwModule m); /* waits for launches of this module */
GW_API gwResult gwModuleGetFunction(gwFunction* out, gwModule m, const char* name);
/* n: in = capacity, out = number of kernels. names stay valid as long as the module. */
GW_API gwResult gwModuleListFunctions(gwModule m, const char** names, uint32_t* n);
GW_API gwResult gwModuleGetGlobal(void** p, size_t* bytes, gwModule m, const char* name);
/* Use caller-owned storage for a .global/.const variable (CUDA's host shadow). Only before the variable is looked up and before the first launch.
 * The initial value from the image is written to storage before the call returns, and never again. From then until the module is unloaded storage is
 * an allocation of the kind `flags`: GW_MEM_DEVICE (__device__, __constant__) or GW_MEM_MANAGED (__managed__). */
GW_API gwResult gwModuleBindGlobal(gwModule m, const char* name, void* storage, size_t bytes, uint32_t flags);

enum { GW_PARAM_INT = 0, GW_PARAM_UINT = 1, GW_PARAM_FLOAT = 2, GW_PARAM_POINTER = 3, GW_PARAM_BYTES = 4 };
typedef struct gwParamInfo { uint8_t kind, align; uint16_t bytes; uint32_t offset; } gwParamInfo;
/* n: in = capacity of out (may be 0 with out == NULL), out = parameter count. Kinds are inferred from use; UINT if unknown. */
GW_API gwResult gwFunctionGetParams(gwFunction f, gwParamInfo* out, uint32_t* n, uint32_t* total_bytes);
enum { GW_FUNC_USES_BARRIER = 1, GW_FUNC_USES_SHARED = 2, GW_FUNC_USES_WARP_OPS = 4, GW_FUNC_USES_ATOMICS = 8, GW_FUNC_EXACT_RANGE_OK = 16 };
GW_API gwResult gwFunctionGetFlags(gwFunction f, uint32_t* flags);

/* ---- launches --------------------------------------------------------------------------------------------------- */

/* args: parameters packed in order at natural alignment (gwFunctionGetParams offsets). Copied. Asynchronous. */
GW_API gwResult gwLaunch(gwFunction f, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, const void* args, size_t args_bytes, gwStream s);
/* args[i] points at parameter i, as in cudaLaunchKernel. */
GW_API gwResult gwLaunchArgs(gwFunction f, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, void* const* args, gwStream s);
/* Runs exactly extent.x*y*z threads; the kernel sees block = a size chosen by ghostwarp and tid/ctaid consistent with it, so
 * it must derive its position only as ctaid*ntid+tid. GW_ERROR_INVALID_CONFIGURATION unless GW_FUNC_EXACT_RANGE_OK. */
GW_API gwResult gwLaunchRange(gwFunction f, gwDim3 extent, const void* args, size_t args_bytes, gwStream s);

enum { GW_DESC_EXACT_RANGE = 1 /* as gwLaunchRange: grid is the extent, block is ignored */ };
typedef struct gwLaunchDesc {
  uint32_t struct_size;
  uint32_t flags;            /* GW_DESC_* */
  gwFunction function;
  gwDim3 grid, block;
  uint32_t dynamic_shared;
  const void* args; size_t args_bytes;
  gwStream stream;
  uint32_t contract;         /* GW_CONTRACT_INHERIT or bits for this launch only; the FMA bit is ignored here */
} gwLaunchDesc;
GW_API gwResult gwLaunchEx(const gwLaunchDesc* d);

/* A host-implemented parallel operation in stream order: how cuBLAS/cuFFT-like libraries and Python run dense.h / prim.h code.
 * fn runs once, may call gwParallelFor, and may touch only the declared spans (undeclared access = undefined ordering).
 * ctx is copied (ctx_bytes <= 256). fn returns GW_OK or an error that becomes sticky. */
typedef struct gwSpan { const void* p; size_t bytes; uint32_t mode; /* GW_READ, GW_WRITE */ } gwSpan;
typedef gwResult (*gwNativeFn)(void* ctx);
GW_API gwResult gwLaunchNative(gwNativeFn fn, const void* ctx, size_t ctx_bytes, const gwSpan* spans, uint32_t nspans, gwStream s);

/* fn(ctx, begin, end, slot) covers [0, n) in pieces of at least `grain`. Blocks. slot < gwDeviceInfo.cores identifies the
 * executing worker. Nested calls run on the calling worker. Do not hold locks that fn needs.
 * The workers serve one leader at a time: calls from several host threads, and launches, take turns. Inside a gwNativeFn call it only from the thread
 * that runs the gwNativeFn. */
GW_API gwResult gwParallelFor(int64_t n, int64_t grain, void (*fn)(void* ctx, int64_t begin, int64_t end, int slot), void* ctx);

/* ---- what really happened --------------------------------------------------------------------------------------- */

enum { GW_REPORT_DENORMALS = 1 /* the launch computed with denormals, which is slow: see GW_CONTRACT_FTZ */ };
typedef struct gwLaunchReport {
  uint32_t struct_size;
  uint32_t used_contract;    /* relaxations that influenced the result; 0 = exact */
  uint32_t passes;           /* bit i: planner pass i (gwPassName) rewrote this launch */
  uint32_t lanes, slots;     /* SIMD lanes per tile row, workers used */
  uint32_t flags;            /* GW_REPORT_* */
  uint64_t epoch;            /* stream epoch of the launch */
  uint64_t threads;          /* threads the launch asked for */
  uint64_t threads_skipped;  /* threads whose result was obtained without running their arithmetic: report as SKIPPED, not THROUGHPUT */
  uint64_t exec_ns;          /* wall time; for fused launches the launch's share by thread count */
  char backend[16];          /* "wfv", "reform", "tier0", "scalar", "interp", "dense", ... */
} gwLaunchReport;
/* Report of the last launch of the stream that has completed. GW_ERROR_NOT_FOUND if none. Kept only with GW_PROFILE=1 or
 * after gwEnableReports(1). */
GW_API gwResult gwEnableReports(int on);
GW_API gwResult gwGetLaunchReport(gwStream s, gwLaunchReport* out);
GW_API const char* gwPassName(uint32_t bit); /* NULL past the last pass */

/* Named monotone counters, for example "launches", "launches.inline", "launches.fused", "jit.compiles", "jit.cache_hits",
 * "steals", "faults", "threads.skipped". GW_ERROR_NOT_FOUND for an unknown name. */
GW_API gwResult gwCounterGet(const char* name, uint64_t* value);
GW_API gwResult gwCounterResetAll(void);
/* Waits for pending work and background compilation: call before timing a warm run. */
GW_API gwResult gwQuiesce(void);
/* For the end of the process: waits for pending work, but at most for a moment for background compilation. The rest of that is dropped, for good. */
GW_API gwResult gwPrepareExit(void);

/* ---- host-program integration (used by the CUDA shim) ------------------------------------------------------------ */

/* Associate a host stub address with a kernel. The function is looked up on first launch. */
GW_API gwResult gwRegisterStub(const void* host_stub, gwModule m, const char* kernel_name);
/* cudaLaunchKernel semantics, keyed by the stub address: the slow path behind fastpath.h. */
GW_API gwResult gwLaunchStub(const void* host_stub, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, void* const* args, gwStream s);
GW_API gwResult gwStubFunction(const void* host_stub, gwFunction* out);

#ifdef __cplusplus
}
#endif
#endif
