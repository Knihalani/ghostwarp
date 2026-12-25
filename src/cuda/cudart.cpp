// libcudart: the CUDA runtime API on top of the public C API of ghostwarp.
//
// Conventions:
//   - Every function that returns an error goes through done(), which records it for cudaGetLastError.
//   - What ghostwarp does not implement goes through unsupported(): it names itself once on stderr and returns cudaErrorNotSupported.
//   - There is one device, number 0. Device memory is process memory, so "host" and "device" pointers to the same allocation are equal.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

#include "cuda/registry.h"
#include "cuda/shim.h"
#include "ghostwarp/fastpath.h"

#pragma GCC visibility push(default)  // the declarations below are the exports of this library
#include "cuda_runtime.h"
extern "C" {
void** __cudaRegisterFatBinary(void* wrapper);
void __cudaRegisterFatBinaryEnd(void** handle);
void __cudaUnregisterFatBinary(void** handle);
void __cudaRegisterFunction(void** handle, const char* host_stub, char* device_function, const char* device_name, int thread_limit, uint3* tid, uint3* bid,
                            dim3* block, dim3* grid, int* warp_size);
void __cudaRegisterVar(void** handle, char* host_var, char* device_address, const char* device_name, int is_extern, size_t size, int constant, int global);
unsigned __cudaPushCallConfiguration(dim3 grid, dim3 block, size_t shared, cudaStream_t stream);
cudaError_t __cudaPopCallConfiguration(dim3* grid, dim3* block, size_t* shared, void* stream);
cudaError_t cudaLaunchKernel_ptsz(const void* func, dim3 grid, dim3 block, void** args, size_t shared, cudaStream_t stream);
// Called by code that gwcc and our headers generate, not by clang.
void __gwRegisterManagedSection(const void* begin, const void* end);
void __gwRegisterLinkedBinary(void*** group, void (*register_globals)(void**), void* wrapper);
void __gwLinkedBinariesComplete(void*** group);
}
#pragma GCC visibility pop

using namespace gw::cuda;

namespace {

static_assert(sizeof(dim3) == sizeof(gwDim3));

cudaError_t done(gwResult r) {
  if (r == GW_OK || r == GW_ERROR_NOT_READY) return cudaError_t(r);  // "not ready" is an answer, not an error
  set_last_error(r);
  return cudaError_t(public_error(r));
}

cudaError_t unsupported(const char* what) {
  static std::mutex mutex;
  static std::set<std::string> named;
  {
    std::lock_guard lock(mutex);
    if (named.insert(what).second) std::fprintf(stderr, "ghostwarp: %s is not supported\n", what);
  }
  return done(GW_ERROR_NOT_SUPPORTED);
}
#define GW_UNSUPPORTED return unsupported(__func__)

// The two special handles and NULL all mean the default stream. A per-thread default stream is only a weaker ordering than the one we give.
gwStream stream_of(cudaStream_t s) { return reinterpret_cast<uintptr_t>(s) <= 2 ? nullptr : reinterpret_cast<gwStream>(s); }
gwEvent event_of(cudaEvent_t e) { return reinterpret_cast<gwEvent>(e); }
gwDim3 dim_of(dim3 d) { return {d.x, d.y, d.z}; }

// ---- what kind of memory a pointer is ------------------------------------------------------------------------------------------------------------

enum class Memory { Pageable, Pinned, Device, Managed };

// Allocations that are not plain device memory, by base address.
struct SpecialMemory {
  struct Block { Memory kind; unsigned flags; };
  std::mutex mutex;
  std::unordered_map<const void*, Block> blocks;
  std::atomic<size_t> count{0};  // lets cudaMalloc/cudaFree-only programs avoid the lock

  void add(const void* p, Memory kind, unsigned flags) {
    std::lock_guard lock(mutex);
    blocks[p] = {kind, flags};
    count.store(blocks.size(), std::memory_order_relaxed);
  }
  void remove(const void* p) {
    if (!count.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(mutex);
    blocks.erase(p);
    count.store(blocks.size(), std::memory_order_relaxed);
  }
  Block of(const void* p) {
    void* base;
    size_t bytes;
    if (gwMemGetRange(p, &base, &bytes) != GW_OK) return {Memory::Pageable, 0};
    if (count.load(std::memory_order_relaxed)) {
      std::lock_guard lock(mutex);
      if (const auto it = blocks.find(base); it != blocks.end()) return it->second;
    }
    return {Memory::Device, 0};
  }
};
SpecialMemory& special() {
  static SpecialMemory* const s = new SpecialMemory;  // never destroyed: used from atexit handlers
  return *s;
}

bool on_device(Memory m) { return m == Memory::Device || m == Memory::Managed; }

// Replaces cudaMemcpyDefault by the direction that the pointers imply.
cudaMemcpyKind direction(const void* dst, const void* src, cudaMemcpyKind kind) {
  if (kind != cudaMemcpyDefault) return kind;
  const bool to = on_device(special().of(dst).kind), from = on_device(special().of(src).kind);
  return to ? (from ? cudaMemcpyDeviceToDevice : cudaMemcpyHostToDevice) : (from ? cudaMemcpyDeviceToHost : cudaMemcpyHostToHost);
}
bool valid(cudaMemcpyKind kind) { return unsigned(kind) <= unsigned(cudaMemcpyDefault); }
constexpr gwResult kInvalidDirection = gwResult(cudaErrorInvalidMemcpyDirection);

// ---- launches --------------------------------------------------------------------------------------------------------------------------------------

// Argument layouts that this thread has used, direct-mapped by stub address.
const StubLayout* cached_layout(const void* stub, gwResult* error) {
  static thread_local const StubLayout* cache[64] = {};
  const StubLayout*& slot = cache[(reinterpret_cast<uintptr_t>(stub) >> 4) % 64];
  if (__builtin_expect(slot && slot->key.load(std::memory_order_acquire) == stub, 1)) return slot;
  const StubLayout* l = nullptr;
  if ((*error = layout_of(stub, &l)) != GW_OK) return nullptr;
  return slot = l;
}

gwResult submit(const void* stub, dim3 grid, dim3 block, void* const* args, size_t shared, cudaStream_t stream) {
  gwResult error = GW_OK;
  const StubLayout* const l = cached_layout(stub, &error);
  if (!l) return error;
  const gwStream s = stream_of(stream);
  if (l->nwords > GW_FAST_WORDS) {
    if (shared > 0xffffffffu) return GW_ERROR_INVALID_CONFIGURATION;
    return gwLaunchStub(stub, dim_of(grid), dim_of(block), uint32_t(shared), args, s);
  }
  uint64_t image[GW_FAST_WORDS];
  l->pack(args, image);
  return gw_fast_launch(stub, dim_of(grid), dim_of(block), shared, args, image, l->nwords, s);
}

gwResult launch(const void* stub, dim3 grid, dim3 block, void* const* args, size_t shared, cudaStream_t stream) {
  static std::atomic<bool> launched{false};
  const gwResult r = submit(stub, grid, block, args, shared, stream);
  if (__builtin_expect(!launched.load(std::memory_order_relaxed), 0)) {
    finish_at_exit();
    launched.store(true, std::memory_order_relaxed);
  }
  return r;
}

// cudaConfigureCall, cudaSetupArgument, cudaLaunch: the way programs launched kernels before CUDA 7.
struct LegacyCall { dim3 grid, block; size_t shared = 0; cudaStream_t stream = nullptr; alignas(16) char args[4096]; };
LegacyCall& legacy() {
  static thread_local std::unique_ptr<LegacyCall> c;
  if (!c) c = std::make_unique<LegacyCall>();
  return *c;
}

// ---- streams ---------------------------------------------------------------------------------------------------------------------------------------

struct StreamInfo { unsigned flags; int priority; unsigned long long id; };
struct Streams {
  std::mutex mutex;
  std::unordered_map<cudaStream_t, StreamInfo> info;
  unsigned long long next_id = 3;
};
Streams& streams() {
  static Streams* const s = new Streams;
  return *s;
}
cudaError_t stream_info(cudaStream_t s, StreamInfo* out) {
  if (reinterpret_cast<uintptr_t>(s) <= 2) { *out = {0, 0, reinterpret_cast<uintptr_t>(s)}; return cudaSuccess; }
  Streams& all = streams();
  std::lock_guard lock(all.mutex);
  const auto it = all.info.find(s);
  if (it == all.info.end()) return done(GW_ERROR_INVALID_HANDLE);
  *out = it->second;
  return cudaSuccess;
}

gwDeviceInfo device_info() {
  gwDeviceInfo d{};
  d.struct_size = sizeof d;
  gwDeviceGetInfo(&d);
  return d;
}

// ---- error texts ------------------------------------------------------------------------------------------------------------------------------------

struct ErrorName { cudaError_t code; const char* name; };
constexpr ErrorName kErrors[] = {
#define E(name) {name, #name},
#include "cuda/cudart_errors.inc"
#undef E
};
const char* error_name(cudaError_t e) {
  for (const ErrorName& n : kErrors) {
    if (n.code == e) return n.name;
  }
  return "unrecognized error code";
}
// "cudaErrorInvalidDeviceFunction" -> "invalid device function".
std::string words_of(const char* name) {
  std::string s = name;
  if (s.starts_with("cudaError")) s = s.substr(9);
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    const bool upper = std::isupper(static_cast<unsigned char>(s[i]));
    const bool starts_word = upper && i && (!std::isupper(static_cast<unsigned char>(s[i - 1])) || (i + 1 < s.size() && std::islower(static_cast<unsigned char>(s[i + 1]))));
    if (starts_word) out += ' ';
    out += char(std::tolower(static_cast<unsigned char>(s[i])));
  }
  return out;
}

}  // namespace

// ---- registration, called by the constructors that clang generates ----------------------------------------------------------------------------------

void** __cudaRegisterFatBinary(void* wrapper) { return register_fat_binary(static_cast<const FatWrapper*>(wrapper)); }
void __cudaRegisterFatBinaryEnd(void** handle) { register_end(handle); }
void __cudaUnregisterFatBinary(void** handle) { unregister(handle); }
void __cudaRegisterFunction(void** handle, const char* host_stub, char*, const char* device_name, int, uint3*, uint3*, dim3*, dim3*, int*) {
  register_function(handle, host_stub, device_name);
}
void __cudaRegisterVar(void** handle, char* host_var, char*, const char* device_name, int, size_t size, int constant, int) {
  register_var(handle, host_var, device_name, size, constant ? VarKind::Constant : VarKind::Global);
}
void __gwRegisterManagedSection(const void* begin, const void* end) { register_managed_section(begin, end); }

// Relocatable device code: every object of a program or shared library registers its image, then all of them are linked. `group` identifies the program.
void __gwRegisterLinkedBinary(void*** group, void (*register_globals)(void**), void* wrapper) {
  const auto* const w = static_cast<const FatWrapper*>(wrapper);
  if (*group) add_image(*group, w);
  else *group = register_fat_binary(w);
  register_globals(*group);
}
void __gwLinkedBinariesComplete(void*** group) {
  if (*group) register_end(*group);
}

unsigned __cudaPushCallConfiguration(dim3 grid, dim3 block, size_t shared, cudaStream_t stream) {
  gw_fast_push(dim_of(grid), dim_of(block), shared, reinterpret_cast<gwStream>(stream));
  return 0;
}
cudaError_t __cudaPopCallConfiguration(dim3* grid, dim3* block, size_t* shared, void* stream) {
  gw_fast_pop(reinterpret_cast<gwDim3*>(grid), reinterpret_cast<gwDim3*>(block), shared, static_cast<gwStream*>(stream));
  return cudaSuccess;
}

// ---- launches ---------------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaLaunchKernel(const void* func, dim3 grid, dim3 block, void** args, size_t shared, cudaStream_t stream) {
  return done(launch(func, grid, block, args, shared, stream));
}
cudaError_t cudaLaunchKernel_ptsz(const void* func, dim3 grid, dim3 block, void** args, size_t shared, cudaStream_t stream) {
  return done(launch(func, grid, block, args, shared, stream));
}
cudaError_t cudaLaunchKernelExC(const cudaLaunchConfig_t* c, const void* func, void** args) {
  if (!c || (c->numAttrs && !c->attrs)) return done(GW_ERROR_INVALID_VALUE);
  for (unsigned i = 0; i < c->numAttrs; i++) {
    switch (c->attrs[i].id) {  // scheduling hints have no effect here; anything else would change what the kernel computes
      case cudaLaunchAttributeIgnore: case cudaLaunchAttributePriority: case cudaLaunchAttributeMemSyncDomain: case cudaLaunchAttributeMemSyncDomainMap: break;
      default: return unsupported("this attribute of cudaLaunchKernelExC");
    }
  }
  return done(launch(func, c->gridDim, c->blockDim, args, c->dynamicSmemBytes, c->stream));
}
cudaError_t cudaLaunchCooperativeKernel(const void*, dim3, dim3, void**, size_t, cudaStream_t) { GW_UNSUPPORTED; }

cudaError_t cudaConfigureCall(dim3 grid, dim3 block, size_t shared, cudaStream_t stream) {
  LegacyCall& c = legacy();
  c.grid = grid, c.block = block, c.shared = shared, c.stream = stream;
  return cudaSuccess;
}
cudaError_t cudaSetupArgument(const void* arg, size_t size, size_t offset) {
  if (offset > sizeof legacy().args || size > sizeof legacy().args - offset) return done(GW_ERROR_INVALID_VALUE);
  std::memcpy(legacy().args + offset, arg, size);
  return cudaSuccess;
}
cudaError_t cudaLaunch(const void* func) {
  LegacyCall& c = legacy();
  gwResult error = GW_OK;
  const StubLayout* const l = cached_layout(func, &error);
  if (!l) return done(error);
  std::vector<void*> args;
  for (const StubLayout::Param& p : l->params) args.push_back(c.args + p.offset);
  return done(launch(func, c.grid, c.block, args.data(), c.shared, c.stream));
}
cudaError_t cudaLaunchHostFunc(cudaStream_t stream, cudaHostFn_t fn, void* user) {
  if (!fn) return done(GW_ERROR_INVALID_VALUE);
  return done(gwLaunchHostFunc(stream_of(stream), fn, user));
}

cudaError_t cudaFuncGetAttributes(cudaFuncAttributes* out, const void* func) {
  gwResult error = GW_OK;
  if (!out) return done(GW_ERROR_INVALID_VALUE);
  if (!cached_layout(func, &error)) return done(error);
  *out = {};
  out->maxThreadsPerBlock = 1024;
  out->maxDynamicSharedSizeBytes = 64 << 20;
  out->ptxVersion = out->binaryVersion = 70;
  return cudaSuccess;
}
cudaError_t cudaFuncSetAttribute(const void*, cudaFuncAttribute, int) { return cudaSuccess; }  // limits here are higher than any value one can ask for
cudaError_t cudaFuncSetCacheConfig(const void*, cudaFuncCache) { return cudaSuccess; }

// One core runs one block at a time, so there is no resident set to fill: any block size does, and one block per core keeps the machine busy.
cudaError_t cudaOccupancyMaxActiveBlocksPerMultiprocessor(int* blocks, const void* func, int block_size, size_t) {
  gwResult error = GW_OK;
  if (!blocks || block_size <= 0 || block_size > 1024) return done(GW_ERROR_INVALID_VALUE);
  if (!cached_layout(func, &error)) return done(error);
  *blocks = 1;
  return cudaSuccess;
}
cudaError_t cudaOccupancyMaxPotentialBlockSize(int* min_grid, int* block_size, const void* func, size_t, int limit) {
  gwResult error = GW_OK;
  if (!min_grid || !block_size || limit < 0) return done(GW_ERROR_INVALID_VALUE);
  if (!cached_layout(func, &error)) return done(error);
  *block_size = limit ? std::min(limit, 256) : 256;
  *min_grid = int(device_info().cores);
  return cudaSuccess;
}

// ---- errors ------------------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaPeekAtLastError(void) {
  gwResult r = last_error();
  if (r == GW_OK) r = gwPeekError();  // a launch that failed after its submission
  return cudaError_t(public_error(r));
}
cudaError_t cudaGetLastError(void) {
  const cudaError_t e = cudaPeekAtLastError();
  set_last_error(GW_OK);
  return e;
}
const char* cudaGetErrorName(cudaError_t e) { return error_name(e); }
const char* cudaGetErrorString(cudaError_t e) {
  static const auto* const texts = [] {
    auto* m = new std::unordered_map<int, std::string>;
    for (const ErrorName& n : kErrors) m->emplace(n.code, words_of(n.name));
    (*m)[cudaSuccess] = "no error";
    (*m)[cudaErrorInvalidValue] = "invalid argument";
    (*m)[cudaErrorMemoryAllocation] = "out of memory";
    return m;
  }();
  const auto it = texts->find(e);
  return it == texts->end() ? "unrecognized error code" : it->second.c_str();
}

// ---- device ------------------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaDeviceSynchronize(void) { return done(gw_fast_sync()); }
cudaError_t cudaGetDeviceCount(int* count) {
  if (!count) return done(GW_ERROR_INVALID_VALUE);
  *count = 1;
  return cudaSuccess;
}
cudaError_t cudaGetDevice(int* device) {
  if (!device) return done(GW_ERROR_INVALID_VALUE);
  *device = 0;
  return cudaSuccess;
}
cudaError_t cudaSetDevice(int device) { return done(device == 0 ? GW_OK : GW_ERROR_INVALID_DEVICE); }
cudaError_t cudaInitDevice(int device, unsigned, unsigned) { return cudaSetDevice(device); }
cudaError_t cudaSetValidDevices(int* devices, int n) {
  for (int i = 0; i < n; i++) {
    if (devices[i] != 0) return done(GW_ERROR_INVALID_DEVICE);
  }
  return cudaSuccess;
}
cudaError_t cudaDeviceReset(void) { return done(gwResetErrors()); }
cudaError_t cudaSetDeviceFlags(unsigned) { return cudaSuccess; }
cudaError_t cudaGetDeviceFlags(unsigned* flags) {
  if (!flags) return done(GW_ERROR_INVALID_VALUE);
  *flags = cudaDeviceScheduleAuto | cudaDeviceMapHost;
  return cudaSuccess;
}
cudaError_t cudaDeviceSetCacheConfig(cudaFuncCache) { return cudaSuccess; }
cudaError_t cudaDeviceGetCacheConfig(cudaFuncCache* config) {
  if (!config) return done(GW_ERROR_INVALID_VALUE);
  *config = cudaFuncCachePreferNone;
  return cudaSuccess;
}
cudaError_t cudaDeviceSetLimit(cudaLimit, size_t) { GW_UNSUPPORTED; }
cudaError_t cudaDeviceGetLimit(size_t*, cudaLimit) { GW_UNSUPPORTED; }
cudaError_t cudaDeviceGetPCIBusId(char* id, int len, int device) {
  if (!id || len < 13) return done(GW_ERROR_INVALID_VALUE);
  if (device) return done(GW_ERROR_INVALID_DEVICE);
  std::snprintf(id, size_t(len), "0000:00:00.0");
  return cudaSuccess;
}
cudaError_t cudaDeviceGetByPCIBusId(int* device, const char* id) {
  if (!device || !id) return done(GW_ERROR_INVALID_VALUE);
  if (!std::strstr(id, "00:00")) return done(GW_ERROR_INVALID_DEVICE);
  *device = 0;
  return cudaSuccess;
}

cudaError_t cudaGetDeviceProperties(cudaDeviceProp* p, int device) {
  if (!p) return done(GW_ERROR_INVALID_VALUE);
  if (device) return done(GW_ERROR_INVALID_DEVICE);
  const gwDeviceInfo d = device_info();
  *p = {};
  std::snprintf(p->name, sizeof p->name, "%s", d.name);
  std::memcpy(p->uuid.bytes, "ghostwarp-cpu-00", 16);
  p->totalGlobalMem = d.mem_total;
  p->sharedMemPerBlock = 64 << 10;
  p->sharedMemPerBlockOptin = p->sharedMemPerMultiprocessor = 64 << 20;
  p->warpSize = int(d.warp_width);
  p->memPitch = 0x7fffffff;
  p->maxThreadsPerBlock = p->maxThreadsPerMultiProcessor = 1024;
  p->maxThreadsDim[0] = p->maxThreadsDim[1] = p->maxThreadsDim[2] = 1024;
  p->maxGridSize[0] = p->maxGridSize[1] = p->maxGridSize[2] = 0x7fffffff;
  p->totalConstMem = 64 << 10;
  p->major = 7;
  p->textureAlignment = p->surfaceAlignment = 256;
  p->multiProcessorCount = int(d.cores);
  p->integrated = 1;  // device memory is host memory
  p->canMapHostMemory = p->concurrentKernels = p->unifiedAddressing = p->asyncEngineCount = 1;
  p->l2CacheSize = int(std::min<uint64_t>(d.l2_bytes, 0x7fffffff));
  p->managedMemory = p->hostNativeAtomicSupported = p->canUseHostPointerForRegisteredMem = 1;
  p->singleToDoublePrecisionPerfRatio = 2;
  p->maxBlocksPerMultiprocessor = 1;
  p->maxWarpsPerMultiprocessor = 32;
  return cudaSuccess;
}
cudaError_t cudaChooseDevice(int* device, const cudaDeviceProp*) { return cudaGetDevice(device); }
cudaError_t cudaDeviceGetAttribute(int* value, cudaDeviceAttr attr, int device) {
  cudaDeviceProp p;
  if (!value) return done(GW_ERROR_INVALID_VALUE);
  if (const cudaError_t e = cudaGetDeviceProperties(&p, device); e != cudaSuccess) return e;
  switch (attr) {
    case cudaDevAttrMaxThreadsPerBlock: *value = p.maxThreadsPerBlock; break;
    case cudaDevAttrMaxBlockDimX: *value = p.maxThreadsDim[0]; break;
    case cudaDevAttrMaxBlockDimY: *value = p.maxThreadsDim[1]; break;
    case cudaDevAttrMaxBlockDimZ: *value = p.maxThreadsDim[2]; break;
    case cudaDevAttrMaxGridDimX: *value = p.maxGridSize[0]; break;
    case cudaDevAttrMaxGridDimY: *value = p.maxGridSize[1]; break;
    case cudaDevAttrMaxGridDimZ: *value = p.maxGridSize[2]; break;
    case cudaDevAttrMaxSharedMemoryPerBlock: *value = int(p.sharedMemPerBlock); break;
    case cudaDevAttrMaxSharedMemoryPerBlockOptin: *value = int(p.sharedMemPerBlockOptin); break;
    case cudaDevAttrTotalConstantMemory: *value = int(p.totalConstMem); break;
    case cudaDevAttrWarpSize: *value = p.warpSize; break;
    case cudaDevAttrMultiProcessorCount: *value = p.multiProcessorCount; break;
    case cudaDevAttrIntegrated: *value = p.integrated; break;
    case cudaDevAttrCanMapHostMemory: *value = p.canMapHostMemory; break;
    case cudaDevAttrConcurrentKernels: *value = p.concurrentKernels; break;
    case cudaDevAttrUnifiedAddressing: *value = p.unifiedAddressing; break;
    case cudaDevAttrL2CacheSize: *value = p.l2CacheSize; break;
    case cudaDevAttrComputeCapabilityMajor: *value = p.major; break;
    case cudaDevAttrComputeCapabilityMinor: *value = p.minor; break;
    case cudaDevAttrManagedMemory: *value = p.managedMemory; break;
    default: return unsupported("this attribute of cudaDeviceGetAttribute");
  }
  return cudaSuccess;
}
cudaError_t cudaDriverGetVersion(int* v) {
  if (!v) return done(GW_ERROR_INVALID_VALUE);
  *v = CUDART_VERSION;
  return cudaSuccess;
}
cudaError_t cudaRuntimeGetVersion(int* v) { return cudaDriverGetVersion(v); }
cudaError_t cudaDeviceCanAccessPeer(int* can, int, int) {
  if (!can) return done(GW_ERROR_INVALID_VALUE);
  *can = 0;
  return cudaSuccess;
}
cudaError_t cudaDeviceEnablePeerAccess(int, unsigned) { return done(GW_ERROR_INVALID_DEVICE); }  // there is no second device
cudaError_t cudaDeviceDisablePeerAccess(int) { return done(GW_ERROR_INVALID_DEVICE); }

// ---- memory ------------------------------------------------------------------------------------------------------------------------------------------

namespace {
cudaError_t allocate(void** out, size_t bytes, uint32_t where, Memory kind, unsigned flags) {
  if (!out) return done(GW_ERROR_INVALID_VALUE);
  const gwResult r = gwMemAlloc(out, bytes, where);
  if (r == GW_OK && *out && kind != Memory::Device) special().add(*out, kind, flags);
  return done(r);
}
}  // namespace

cudaError_t cudaMalloc(void** p, size_t bytes) { return allocate(p, bytes, GW_MEM_DEVICE, Memory::Device, 0); }
cudaError_t cudaMallocAsync(void** p, size_t bytes, cudaStream_t) { return cudaMalloc(p, bytes); }
cudaError_t cudaMallocManaged(void** p, size_t bytes, unsigned flags) { return allocate(p, bytes, GW_MEM_MANAGED, Memory::Managed, flags); }
cudaError_t cudaHostAlloc(void** p, size_t bytes, unsigned flags) { return allocate(p, bytes, GW_MEM_HOST, Memory::Pinned, flags); }
cudaError_t cudaMallocHost(void** p, size_t bytes) { return cudaHostAlloc(p, bytes, cudaHostAllocDefault); }
cudaError_t cudaFree(void* p) {
  special().remove(p);
  return done(gwMemFree(p));
}
cudaError_t cudaFreeAsync(void* p, cudaStream_t s) {
  special().remove(p);
  return done(gwMemFreeAsync(p, stream_of(s)));
}
cudaError_t cudaFreeHost(void* p) { return cudaFree(p); }

cudaError_t cudaMallocPitch(void** p, size_t* pitch, size_t width, size_t height) {
  if (!p || !pitch) return done(GW_ERROR_INVALID_VALUE);
  size_t bytes = (width + 63) & ~size_t(63);
  if (bytes % 4096 == 0) bytes += 64;  // rows a multiple of 4 KB apart fall into the same cache set
  *pitch = bytes;
  return cudaMalloc(p, bytes * height);
}
cudaError_t cudaMalloc3D(cudaPitchedPtr* p, cudaExtent e) {
  if (!p) return done(GW_ERROR_INVALID_VALUE);
  void* data;
  size_t pitch;
  const cudaError_t r = cudaMallocPitch(&data, &pitch, e.width, e.height * e.depth);
  if (r == cudaSuccess) *p = {data, pitch, e.width, e.height};
  return r;
}

cudaError_t cudaHostRegister(void* p, size_t bytes, unsigned flags) {
  const gwResult r = gwMemRegister(p, bytes);
  if (r == GW_OK) special().add(p, Memory::Pinned, flags);
  return done(r);
}
cudaError_t cudaHostUnregister(void* p) {
  const gwResult r = gwMemUnregister(p);
  if (r == GW_OK) special().remove(p);
  return done(r);
}
cudaError_t cudaHostGetDevicePointer(void** device, void* host, unsigned flags) {
  if (!device || flags || special().of(host).kind != Memory::Pinned) return done(GW_ERROR_INVALID_VALUE);
  *device = host;
  return cudaSuccess;
}
cudaError_t cudaHostGetFlags(unsigned* flags, void* host) {
  const SpecialMemory::Block b = special().of(host);
  if (!flags || b.kind != Memory::Pinned) return done(GW_ERROR_INVALID_VALUE);
  *flags = b.flags;
  return cudaSuccess;
}
cudaError_t cudaPointerGetAttributes(cudaPointerAttributes* a, const void* p) {
  if (!a) return done(GW_ERROR_INVALID_VALUE);
  const Memory kind = special().of(p).kind;
  void* const q = const_cast<void*>(p);
  switch (kind) {
    case Memory::Pageable: *a = {cudaMemoryTypeUnregistered, -1, nullptr, nullptr}; break;
    case Memory::Pinned: *a = {cudaMemoryTypeHost, 0, q, q}; break;
    case Memory::Device: *a = {cudaMemoryTypeDevice, 0, q, nullptr}; break;
    case Memory::Managed: *a = {cudaMemoryTypeManaged, 0, q, q}; break;
  }
  return cudaSuccess;
}
cudaError_t cudaMemGetInfo(size_t* free_bytes, size_t* total) {
  uint64_t f = 0, t = 0;
  if (!free_bytes || !total) return done(GW_ERROR_INVALID_VALUE);
  const gwResult r = gwMemGetInfo(&f, &t);
  if (r == GW_OK) *free_bytes = f, *total = t;
  return done(r);
}
// Managed memory never moves, so there is nothing to prefetch and no advice to follow.
cudaError_t cudaMemPrefetchAsync(const void* p, size_t, int, cudaStream_t) { return done(special().of(p).kind == Memory::Managed ? GW_OK : GW_ERROR_INVALID_VALUE); }
cudaError_t cudaMemAdvise(const void* p, size_t, cudaMemoryAdvise, int) { return done(special().of(p).kind == Memory::Managed ? GW_OK : GW_ERROR_INVALID_VALUE); }
cudaError_t cudaMemRangeGetAttribute(void*, size_t, cudaMemRangeAttribute, const void*, size_t) { GW_UNSUPPORTED; }
cudaError_t cudaDeviceGetDefaultMemPool(cudaMemPool_t*, int) { GW_UNSUPPORTED; }
cudaError_t cudaMemPoolSetAttribute(cudaMemPool_t, cudaMemPoolAttr, void*) { GW_UNSUPPORTED; }
cudaError_t cudaMemPoolTrimTo(cudaMemPool_t, size_t) { GW_UNSUPPORTED; }
cudaError_t cudaCtxResetPersistingL2Cache(void) { return cudaSuccess; }

// ---- copies and fills ----------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaMemcpy(void* dst, const void* src, size_t bytes, cudaMemcpyKind kind) {
  if (!valid(kind)) return done(kInvalidDirection);
  switch (direction(dst, src, kind)) {
    case cudaMemcpyHostToDevice: return done(gwMemcpyFromHost(dst, src, bytes, nullptr));
    case cudaMemcpyDeviceToDevice: return done(gwMemcpy(dst, src, bytes, nullptr));
    default: return done(gwMemcpy(dst, src, bytes, GW_STREAM_BLOCKING));  // the host may look at dst when this returns
  }
}
cudaError_t cudaMemcpyAsync(void* dst, const void* src, size_t bytes, cudaMemcpyKind kind, cudaStream_t s) {
  if (!valid(kind)) return done(kInvalidDirection);
  return done(gwMemcpy(dst, src, bytes, stream_of(s)));
}
cudaError_t cudaMemcpy2D(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, cudaMemcpyKind kind) {
  if (!valid(kind)) return done(kInvalidDirection);
  if (width > dpitch || width > spitch) return done(gwResult(cudaErrorInvalidPitchValue));
  const bool on_device_only = direction(dst, src, kind) == cudaMemcpyDeviceToDevice;
  return done(gwMemcpy2D(dst, dpitch, src, spitch, width, height, on_device_only ? nullptr : GW_STREAM_BLOCKING));
}
cudaError_t cudaMemcpy2DAsync(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, cudaMemcpyKind kind, cudaStream_t s) {
  if (!valid(kind)) return done(kInvalidDirection);
  if (width > dpitch || width > spitch) return done(gwResult(cudaErrorInvalidPitchValue));
  return done(gwMemcpy2D(dst, dpitch, src, spitch, width, height, stream_of(s)));
}
cudaError_t cudaMemcpyPeer(void* dst, int d, const void* src, int s, size_t bytes) {
  if (d || s) return done(GW_ERROR_INVALID_DEVICE);
  return done(gwMemcpy(dst, src, bytes, nullptr));
}
cudaError_t cudaMemcpyPeerAsync(void* dst, int d, const void* src, int s, size_t bytes, cudaStream_t stream) {
  if (d || s) return done(GW_ERROR_INVALID_DEVICE);
  return done(gwMemcpy(dst, src, bytes, stream_of(stream)));
}

namespace {
gwResult copy_3d(const cudaMemcpy3DParms& c, gwStream s) {
  const auto at = [](const cudaPitchedPtr& p, const cudaPos& o, size_t z) {
    return static_cast<char*>(p.ptr) + ((o.z + z) * p.ysize + o.y) * p.pitch + o.x;
  };
  if (c.extent.width > c.srcPtr.pitch || c.extent.width > c.dstPtr.pitch) return gwResult(cudaErrorInvalidPitchValue);
  for (size_t z = 0; z < c.extent.depth; z++) {
    const gwResult r = gwMemcpy2D(at(c.dstPtr, c.dstPos, z), c.dstPtr.pitch, at(c.srcPtr, c.srcPos, z), c.srcPtr.pitch, c.extent.width, c.extent.height, s);
    if (r != GW_OK) return r;
  }
  return GW_OK;
}
gwResult fill_rows(void* p, size_t pitch, int value, size_t width, size_t height, gwStream s) {
  if (width > pitch && height > 1) return gwResult(cudaErrorInvalidPitchValue);
  if (width == pitch) return gwMemset(p, uint8_t(value), 1, width * height, s);
  for (size_t y = 0; y < height; y++) {
    if (const gwResult r = gwMemset(static_cast<char*>(p) + y * pitch, uint8_t(value), 1, width, s); r != GW_OK) return r;
  }
  return GW_OK;
}
}  // namespace

cudaError_t cudaMemcpy3D(const cudaMemcpy3DParms* p) {
  if (!p) return done(GW_ERROR_INVALID_VALUE);
  if (p->srcArray || p->dstArray) return unsupported("cudaMemcpy3D with cudaArrays");
  return done(copy_3d(*p, GW_STREAM_BLOCKING));
}
cudaError_t cudaMemcpy3DAsync(const cudaMemcpy3DParms* p, cudaStream_t s) {
  if (!p) return done(GW_ERROR_INVALID_VALUE);
  if (p->srcArray || p->dstArray) return unsupported("cudaMemcpy3DAsync with cudaArrays");
  return done(copy_3d(*p, stream_of(s)));
}

cudaError_t cudaMemset(void* p, int value, size_t bytes) { return done(gwMemset(p, uint8_t(value), 1, bytes, nullptr)); }
cudaError_t cudaMemsetAsync(void* p, int value, size_t bytes, cudaStream_t s) { return done(gwMemset(p, uint8_t(value), 1, bytes, stream_of(s))); }
cudaError_t cudaMemset2D(void* p, size_t pitch, int value, size_t width, size_t height) { return done(fill_rows(p, pitch, value, width, height, nullptr)); }
cudaError_t cudaMemset2DAsync(void* p, size_t pitch, int value, size_t width, size_t height, cudaStream_t s) {
  return done(fill_rows(p, pitch, value, width, height, stream_of(s)));
}
cudaError_t cudaMemset3D(cudaPitchedPtr p, int value, cudaExtent e) {
  for (size_t z = 0; z < e.depth; z++) {
    const gwResult r = fill_rows(static_cast<char*>(p.ptr) + z * p.ysize * p.pitch, p.pitch, value, e.width, e.height, nullptr);
    if (r != GW_OK) return done(r);
  }
  return cudaSuccess;
}

// ---- device variables ----------------------------------------------------------------------------------------------------------------------------------

namespace {
constexpr gwResult kInvalidSymbol = gwResult(cudaErrorInvalidSymbol);

gwResult symbol_range(const void* var, size_t offset, size_t bytes, char** at) {
  void* storage;
  size_t size;
  if (variable_of(var, &storage, &size) != GW_OK) return kInvalidSymbol;
  if (offset > size || bytes > size - offset) return GW_ERROR_INVALID_VALUE;
  *at = static_cast<char*>(storage) + offset;
  return GW_OK;
}
}  // namespace

cudaError_t cudaGetSymbolAddress(void** p, const void* var) {
  char* at;
  if (!p) return done(GW_ERROR_INVALID_VALUE);
  const gwResult r = symbol_range(var, 0, 0, &at);
  if (r == GW_OK) *p = at;
  return done(r);
}
cudaError_t cudaGetSymbolSize(size_t* bytes, const void* var) {
  void* storage;
  if (!bytes) return done(GW_ERROR_INVALID_VALUE);
  return done(variable_of(var, &storage, bytes) == GW_OK ? GW_OK : kInvalidSymbol);
}
cudaError_t cudaMemcpyToSymbol(const void* var, const void* src, size_t bytes, size_t offset, cudaMemcpyKind kind) {
  char* at;
  if (const gwResult r = symbol_range(var, offset, bytes, &at); r != GW_OK) return done(r);
  return cudaMemcpy(at, src, bytes, kind);
}
cudaError_t cudaMemcpyFromSymbol(void* dst, const void* var, size_t bytes, size_t offset, cudaMemcpyKind kind) {
  char* at;
  if (const gwResult r = symbol_range(var, offset, bytes, &at); r != GW_OK) return done(r);
  return cudaMemcpy(dst, at, bytes, kind);
}
cudaError_t cudaMemcpyToSymbolAsync(const void* var, const void* src, size_t bytes, size_t offset, cudaMemcpyKind kind, cudaStream_t s) {
  char* at;
  if (const gwResult r = symbol_range(var, offset, bytes, &at); r != GW_OK) return done(r);
  return cudaMemcpyAsync(at, src, bytes, kind, s);
}
cudaError_t cudaMemcpyFromSymbolAsync(void* dst, const void* var, size_t bytes, size_t offset, cudaMemcpyKind kind, cudaStream_t s) {
  char* at;
  if (const gwResult r = symbol_range(var, offset, bytes, &at); r != GW_OK) return done(r);
  return cudaMemcpyAsync(dst, at, bytes, kind, s);
}

// ---- streams --------------------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaStreamCreateWithPriority(cudaStream_t* out, unsigned flags, int priority) {
  gwStream s;
  if (!out || flags > cudaStreamNonBlocking) return done(GW_ERROR_INVALID_VALUE);
  if (const gwResult r = gwStreamCreate(&s); r != GW_OK) return done(r);
  *out = reinterpret_cast<cudaStream_t>(s);
  Streams& all = streams();
  std::lock_guard lock(all.mutex);
  all.info[*out] = {flags, priority, all.next_id++};
  return cudaSuccess;
}
cudaError_t cudaStreamCreateWithFlags(cudaStream_t* out, unsigned flags) { return cudaStreamCreateWithPriority(out, flags, 0); }
cudaError_t cudaStreamCreate(cudaStream_t* out) { return cudaStreamCreateWithPriority(out, cudaStreamDefault, 0); }
cudaError_t cudaStreamDestroy(cudaStream_t s) {
  if (!stream_of(s)) return done(GW_ERROR_INVALID_HANDLE);
  const gwResult r = gwStreamDestroy(stream_of(s));
  if (r == GW_OK) {
    std::lock_guard lock(streams().mutex);
    streams().info.erase(s);
  }
  return done(r);
}
cudaError_t cudaStreamSynchronize(cudaStream_t s) { return done(gwStreamSync(stream_of(s))); }
cudaError_t cudaStreamQuery(cudaStream_t s) { return done(gwStreamQuery(stream_of(s))); }
cudaError_t cudaStreamWaitEvent(cudaStream_t s, cudaEvent_t e, unsigned flags) {
  if (flags) return done(GW_ERROR_INVALID_VALUE);
  return done(gwStreamWaitEvent(stream_of(s), event_of(e)));
}
cudaError_t cudaStreamGetPriority(cudaStream_t s, int* priority) {
  StreamInfo i;
  if (!priority) return done(GW_ERROR_INVALID_VALUE);
  const cudaError_t e = stream_info(s, &i);
  if (e == cudaSuccess) *priority = i.priority;
  return e;
}
cudaError_t cudaStreamGetFlags(cudaStream_t s, unsigned* flags) {
  StreamInfo i;
  if (!flags) return done(GW_ERROR_INVALID_VALUE);
  const cudaError_t e = stream_info(s, &i);
  if (e == cudaSuccess) *flags = i.flags;
  return e;
}
cudaError_t cudaStreamGetId(cudaStream_t s, unsigned long long* id) {
  StreamInfo i;
  if (!id) return done(GW_ERROR_INVALID_VALUE);
  const cudaError_t e = stream_info(s, &i);
  if (e == cudaSuccess) *id = i.id;
  return e;
}
cudaError_t cudaStreamAddCallback(cudaStream_t s, cudaStreamCallback_t fn, void* user, unsigned flags) {
  struct Call { cudaStreamCallback_t fn; cudaStream_t stream; void* user; };
  if (!fn || flags) return done(GW_ERROR_INVALID_VALUE);
  auto call = std::make_unique<Call>(Call{fn, s, user});
  const auto run = [](void* p) {
    const std::unique_ptr<Call> c(static_cast<Call*>(p));
    c->fn(c->stream, cudaError_t(public_error(gwPeekError())), c->user);
  };
  const gwResult r = gwLaunchHostFunc(stream_of(s), run, call.get());
  if (r == GW_OK) call.release();
  return done(r);
}

// ---- events ---------------------------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaEventCreateWithFlags(cudaEvent_t* out, unsigned flags) {
  if (!out || flags & ~unsigned(cudaEventBlockingSync | cudaEventDisableTiming | cudaEventInterprocess)) return done(GW_ERROR_INVALID_VALUE);
  if (flags & cudaEventInterprocess) return unsupported("cudaEventInterprocess");
  gwEvent e;
  const gwResult r = gwEventCreate(&e, flags & cudaEventDisableTiming ? GW_EVENT_NO_TIMING : GW_EVENT_DEFAULT);
  if (r == GW_OK) *out = reinterpret_cast<cudaEvent_t>(e);
  return done(r);
}
cudaError_t cudaEventCreate(cudaEvent_t* out) { return cudaEventCreateWithFlags(out, cudaEventDefault); }
cudaError_t cudaEventDestroy(cudaEvent_t e) { return done(gwEventDestroy(event_of(e))); }
cudaError_t cudaEventRecord(cudaEvent_t e, cudaStream_t s) { return done(gwEventRecord(event_of(e), stream_of(s))); }
cudaError_t cudaEventRecordWithFlags(cudaEvent_t e, cudaStream_t s, unsigned flags) {
  if (flags) return done(GW_ERROR_INVALID_VALUE);
  return cudaEventRecord(e, s);
}
cudaError_t cudaEventSynchronize(cudaEvent_t e) { return done(gwEventSync(event_of(e))); }
cudaError_t cudaEventQuery(cudaEvent_t e) { return done(gwEventQuery(event_of(e))); }
cudaError_t cudaEventElapsedTime(float* ms, cudaEvent_t start, cudaEvent_t end) {
  uint64_t ns = 0;
  if (!ms) return done(GW_ERROR_INVALID_VALUE);
  const gwResult r = gwEventElapsedNs(event_of(start), event_of(end), &ns);
  if (r == GW_OK) *ms = float(double(ns) * 1e-6);
  return done(r);
}

// ---- arrays, textures, surfaces -------------------------------------------------------------------------------------------------------------------------

cudaError_t cudaMallocArray(cudaArray_t*, const cudaChannelFormatDesc*, size_t, size_t, unsigned) { GW_UNSUPPORTED; }
cudaError_t cudaMalloc3DArray(cudaArray_t*, const cudaChannelFormatDesc*, cudaExtent, unsigned) { GW_UNSUPPORTED; }
cudaError_t cudaFreeArray(cudaArray_t a) { return a ? unsupported(__func__) : cudaSuccess; }
cudaError_t cudaMemcpy2DToArray(cudaArray_t, size_t, size_t, const void*, size_t, size_t, size_t, cudaMemcpyKind) { GW_UNSUPPORTED; }
cudaError_t cudaMemcpy2DFromArray(void*, size_t, cudaArray_const_t, size_t, size_t, size_t, size_t, cudaMemcpyKind) { GW_UNSUPPORTED; }
cudaError_t cudaCreateTextureObject(cudaTextureObject_t*, const cudaResourceDesc*, const cudaTextureDesc*, const cudaResourceViewDesc*) { GW_UNSUPPORTED; }
cudaError_t cudaDestroyTextureObject(cudaTextureObject_t t) { return t ? unsupported(__func__) : cudaSuccess; }
cudaError_t cudaCreateSurfaceObject(cudaSurfaceObject_t*, const cudaResourceDesc*) { GW_UNSUPPORTED; }
cudaError_t cudaDestroySurfaceObject(cudaSurfaceObject_t s) { return s ? unsupported(__func__) : cudaSuccess; }
