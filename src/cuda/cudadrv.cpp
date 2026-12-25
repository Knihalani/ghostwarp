// libcuda: the CUDA driver API on top of the public C API of ghostwarp. Every function of toolkit/include/cuda.h, and nothing else, so a program that
// looks up a missing function finds out at once.
//
// Differences from a real driver: there is one device and one address space. A context is a handle without contents, and calls that would need a current
// context work without one. Synchronous calls behave as the header of the public API says.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "cuda/fatbin.h"
#include "cuda/memory_kinds.h"
#include "cuda/registry.h"
#include "cuda/shim.h"

#pragma GCC visibility push(default)
#include "cuda.h"
#pragma GCC visibility pop

using namespace gw::cuda;

struct CUctx_st { unsigned flags; };
struct CUlinkState_st { std::vector<FatImage> images; std::string output; };

namespace {

CUresult done(gwResult r) { return CUresult(public_error(r)); }

CUresult unsupported(const std::string& what) {
  static std::mutex mutex;
  static std::set<std::string> named;
  std::lock_guard lock(mutex);
  if (named.insert(what).second) std::fprintf(stderr, "ghostwarp: %s is not supported\n", what.c_str());
  return CUDA_ERROR_NOT_SUPPORTED;
}

void* pointer(CUdeviceptr p) { return reinterpret_cast<void*>(p); }
CUdeviceptr address(const void* p) { return reinterpret_cast<CUdeviceptr>(p); }
gwStream stream_of(CUstream s) { return reinterpret_cast<uintptr_t>(s) <= 2 ? nullptr : reinterpret_cast<gwStream>(s); }
gwEvent event_of(CUevent e) { return reinterpret_cast<gwEvent>(e); }
gwModule module_handle(CUmodule m) { return reinterpret_cast<gwModule>(m); }
gwFunction function_of(CUfunction f) { return reinterpret_cast<gwFunction>(f); }

CUctx_st g_primary{0};
int g_primary_users = 0;
std::mutex g_primary_mutex;
thread_local std::vector<CUcontext> t_contexts;  // the last one is current

gwDeviceInfo device_info() {
  gwDeviceInfo d{};
  d.struct_size = sizeof d;
  gwDeviceGetInfo(&d);
  return d;
}

// Where cuModuleLoadDataEx and cuLinkCreate want error messages.
struct ErrorLog {
  char* text = nullptr;
  size_t bytes = 0;
  void** bytes_value = nullptr;  // receives the number of bytes written

  ErrorLog(unsigned n, const CUjit_option* options, void** values) {
    for (unsigned i = 0; i < n; i++) {
      if (options[i] == CU_JIT_ERROR_LOG_BUFFER) text = static_cast<char*>(values[i]);
      if (options[i] == CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES) bytes = reinterpret_cast<uintptr_t>(values[i]) & 0xffffffffu, bytes_value = &values[i];
    }
  }
  void write(const std::string& message) const {
    if (!text || !bytes) return;
    const size_t n = std::min(bytes - 1, message.size());
    std::memcpy(text, message.data(), n);
    text[n] = 0;
    if (bytes_value) *bytes_value = reinterpret_cast<void*>(n + 1);
  }
};

CUresult load(CUmodule* out, const void* image, const ErrorLog& log) {
  if (!out || !image) return CUDA_ERROR_INVALID_VALUE;
  uint32_t magic;
  std::memcpy(&magic, image, sizeof magic);
  if (magic == uint32_t(kFatMagic)) {  // the wrapper that compilers put around a container
    image = static_cast<const FatWrapper*>(image)->image;
    std::memcpy(&magic, image, sizeof magic);
  }
  std::vector<std::string> ptx;
  if (magic == kContainerMagic) {
    ptx = extract_all_ptx(image);
  } else if (std::memcmp(image, "\177ELF", 4) != 0) {
    ptx.push_back(static_cast<const char*>(image));
  }
  if (ptx.empty()) {
    log.write("ghostwarp needs PTX: this image has only machine code for a GPU");
    return CUDA_ERROR_NO_BINARY_FOR_GPU;
  }
  std::vector<const void*> data;
  std::vector<size_t> bytes;
  for (const std::string& p : ptx) data.push_back(p.data()), bytes.push_back(p.size());
  gwModuleOptions options{};
  options.struct_size = sizeof options;
  options.contract = uint32_t(GW_CONTRACT_INHERIT);
  options.eager = 1;  // the caller expects errors now
  gwModule m = nullptr;
  const gwResult r = gwModuleLinkData(&m, data.data(), bytes.data(), uint32_t(data.size()), &options);
  if (r == GW_OK) {
    *out = reinterpret_cast<CUmodule>(m);
  } else {
    std::string detail(gwGetLastErrorDetail(nullptr, 0) + 1, '\0');
    gwGetLastErrorDetail(detail.data(), detail.size());
    detail.pop_back();
    log.write(detail);
  }
  return done(r);
}

bool read_file(const char* path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out->assign(std::istreambuf_iterator<char>(in), {});
  return true;
}

CUresult allocate(void** out, size_t bytes, uint32_t where, Memory kind, unsigned flags) {
  if (!out || !bytes) return CUDA_ERROR_INVALID_VALUE;
  const gwResult r = gwMemAlloc(out, bytes, where);
  if (r == GW_OK && kind != Memory::Device) MemoryKinds::get().add(*out, kind, flags);
  return done(r);
}
CUresult release(void* p) {
  MemoryKinds::get().remove(p);
  return done(gwMemFree(p));
}

CUresult copy_2d(const CUDA_MEMCPY2D* c, gwStream s) {
  if (!c || c->srcMemoryType == CU_MEMORYTYPE_ARRAY || c->dstMemoryType == CU_MEMORYTYPE_ARRAY) {
    return c ? unsupported("cuMemcpy2D with CUDA arrays") : CUDA_ERROR_INVALID_VALUE;
  }
  const size_t spitch = c->srcPitch ? c->srcPitch : c->WidthInBytes, dpitch = c->dstPitch ? c->dstPitch : c->WidthInBytes;
  if (c->WidthInBytes > spitch || c->WidthInBytes > dpitch) return CUDA_ERROR_INVALID_VALUE;
  const auto* src = static_cast<const char*>(c->srcMemoryType == CU_MEMORYTYPE_HOST ? c->srcHost : pointer(c->srcDevice));
  auto* dst = static_cast<char*>(c->dstMemoryType == CU_MEMORYTYPE_HOST ? c->dstHost : pointer(c->dstDevice));
  return done(gwMemcpy2D(dst + c->dstY * dpitch + c->dstXInBytes, dpitch, src + c->srcY * spitch + c->srcXInBytes, spitch, c->WidthInBytes, c->Height, s));
}
CUresult fill_2d(CUdeviceptr p, size_t pitch, uint32_t value, uint32_t value_bytes, size_t width, size_t height) {
  if (height > 1 && width * value_bytes > pitch) return CUDA_ERROR_INVALID_VALUE;
  for (size_t y = 0; y < height; y++) {
    if (const gwResult r = gwMemset(pointer(p + y * pitch), value, value_bytes, width, nullptr); r != GW_OK) return done(r);
  }
  return CUDA_SUCCESS;
}

struct ErrorName { CUresult code; const char* name; };
constexpr ErrorName kErrors[] = {
#define E(name) {name, #name},
#include "cuda/cudadrv_errors.inc"
#undef E
};

}  // namespace

// ---- errors, version, device --------------------------------------------------------------------------------------------------------------------------

CUresult cuInit(unsigned flags) {
  watch_for_exit();
  return flags ? CUDA_ERROR_INVALID_VALUE : CUDA_SUCCESS;
}
CUresult cuDriverGetVersion(int* version) {
  if (!version) return CUDA_ERROR_INVALID_VALUE;
  *version = CUDA_VERSION;
  return CUDA_SUCCESS;
}
CUresult cuGetErrorName(CUresult error, const char** out) {
  for (const ErrorName& n : kErrors) {
    if (n.code == error) { *out = n.name; return CUDA_SUCCESS; }
  }
  return CUDA_ERROR_INVALID_VALUE;
}
CUresult cuGetErrorString(CUresult error, const char** out) { return cuGetErrorName(error, out); }

CUresult cuDeviceGetCount(int* count) {
  if (!count) return CUDA_ERROR_INVALID_VALUE;
  *count = 1;
  return CUDA_SUCCESS;
}
CUresult cuDeviceGet(CUdevice* device, int ordinal) {
  if (!device) return CUDA_ERROR_INVALID_VALUE;
  if (ordinal) return CUDA_ERROR_INVALID_DEVICE;
  *device = 0;
  return CUDA_SUCCESS;
}
CUresult cuDeviceGetName(char* name, int len, CUdevice dev) {
  if (!name || len <= 0) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  std::snprintf(name, size_t(len), "%s", device_info().name);
  return CUDA_SUCCESS;
}
CUresult cuDeviceGetUuid(CUuuid* uuid, CUdevice dev) {
  if (!uuid) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  std::memcpy(uuid->bytes, "ghostwarp-cpu-00", 16);
  return CUDA_SUCCESS;
}
CUresult cuDeviceTotalMem(size_t* bytes, CUdevice dev) {
  if (!bytes) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  *bytes = device_info().mem_total;
  return CUDA_SUCCESS;
}
CUresult cuDeviceComputeCapability(int* major, int* minor, CUdevice dev) {
  if (!major || !minor) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  *major = 7, *minor = 0;
  return CUDA_SUCCESS;
}
CUresult cuDeviceGetAttribute(int* value, CUdevice_attribute attribute, CUdevice dev) {
  if (!value) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  switch (attribute) {
    case CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK:
    case CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_X:
    case CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Y:
    case CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Z: *value = 1024; break;
    case CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_X:
    case CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Y:
    case CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Z: *value = 0x7fffffff; break;
    case CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK: *value = 64 << 10; break;
    case CU_DEVICE_ATTRIBUTE_TOTAL_CONSTANT_MEMORY: *value = 64 << 10; break;
    case CU_DEVICE_ATTRIBUTE_WARP_SIZE: *value = 32; break;
    case CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT: *value = int(device_info().cores); break;
    case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR: *value = 7; break;
    case CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR: *value = 0; break;
    case CU_DEVICE_ATTRIBUTE_INTEGRATED:
    case CU_DEVICE_ATTRIBUTE_CAN_MAP_HOST_MEMORY:
    case CU_DEVICE_ATTRIBUTE_CONCURRENT_KERNELS:
    case CU_DEVICE_ATTRIBUTE_UNIFIED_ADDRESSING:
    case CU_DEVICE_ATTRIBUTE_MANAGED_MEMORY: *value = 1; break;
    default: return unsupported("attribute " + std::to_string(int(attribute)) + " of cuDeviceGetAttribute");
  }
  return CUDA_SUCCESS;
}

// ---- contexts --------------------------------------------------------------------------------------------------------------------------------------------

CUresult cuDevicePrimaryCtxRetain(CUcontext* out, CUdevice dev) {
  if (!out) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  std::lock_guard lock(g_primary_mutex);
  g_primary_users++;
  *out = &g_primary;
  return CUDA_SUCCESS;
}
CUresult cuDevicePrimaryCtxRelease(CUdevice dev) {
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  std::lock_guard lock(g_primary_mutex);
  if (!g_primary_users) return CUDA_ERROR_INVALID_CONTEXT;
  g_primary_users--;
  return CUDA_SUCCESS;
}
CUresult cuDevicePrimaryCtxReset(CUdevice dev) { return dev ? CUDA_ERROR_INVALID_DEVICE : done(gwResetErrors()); }
CUresult cuDevicePrimaryCtxSetFlags(CUdevice dev, unsigned flags) {
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  g_primary.flags = flags;
  return CUDA_SUCCESS;
}
CUresult cuDevicePrimaryCtxGetState(CUdevice dev, unsigned* flags, int* active) {
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  std::lock_guard lock(g_primary_mutex);
  if (flags) *flags = g_primary.flags;
  if (active) *active = g_primary_users > 0;
  return CUDA_SUCCESS;
}
CUresult cuCtxCreate(CUcontext* out, unsigned flags, CUdevice dev) {
  if (!out) return CUDA_ERROR_INVALID_VALUE;
  if (dev) return CUDA_ERROR_INVALID_DEVICE;
  *out = new CUctx_st{flags};
  t_contexts.push_back(*out);
  return CUDA_SUCCESS;
}
CUresult cuCtxDestroy(CUcontext c) {
  if (!c) return CUDA_ERROR_INVALID_CONTEXT;
  const gwResult r = gwDeviceSync();
  std::erase(t_contexts, c);
  if (c != &g_primary) delete c;
  return done(r);
}
CUresult cuCtxPushCurrent(CUcontext c) {
  if (!c) return CUDA_ERROR_INVALID_CONTEXT;
  t_contexts.push_back(c);
  return CUDA_SUCCESS;
}
CUresult cuCtxPopCurrent(CUcontext* out) {
  if (t_contexts.empty()) return CUDA_ERROR_INVALID_CONTEXT;
  if (out) *out = t_contexts.back();
  t_contexts.pop_back();
  return CUDA_SUCCESS;
}
CUresult cuCtxSetCurrent(CUcontext c) {
  if (!t_contexts.empty()) t_contexts.pop_back();
  if (c) t_contexts.push_back(c);
  return CUDA_SUCCESS;
}
CUresult cuCtxGetCurrent(CUcontext* out) {
  if (!out) return CUDA_ERROR_INVALID_VALUE;
  *out = t_contexts.empty() ? nullptr : t_contexts.back();
  return CUDA_SUCCESS;
}
CUresult cuCtxGetDevice(CUdevice* device) {
  if (!device) return CUDA_ERROR_INVALID_VALUE;
  if (t_contexts.empty()) return CUDA_ERROR_INVALID_CONTEXT;
  *device = 0;
  return CUDA_SUCCESS;
}
CUresult cuCtxGetFlags(unsigned* flags) {
  if (!flags) return CUDA_ERROR_INVALID_VALUE;
  if (t_contexts.empty()) return CUDA_ERROR_INVALID_CONTEXT;
  *flags = t_contexts.back()->flags;
  return CUDA_SUCCESS;
}
CUresult cuCtxGetApiVersion(CUcontext, unsigned* version) {
  if (!version) return CUDA_ERROR_INVALID_VALUE;
  *version = CUDA_VERSION;
  return CUDA_SUCCESS;
}
CUresult cuCtxSynchronize(void) { return done(gwDeviceSync()); }

// ---- modules -----------------------------------------------------------------------------------------------------------------------------------------------

CUresult cuModuleLoadDataEx(CUmodule* out, const void* image, unsigned n, CUjit_option* options, void** values) {
  if (n && (!options || !values)) return CUDA_ERROR_INVALID_VALUE;
  return load(out, image, ErrorLog(n, options, values));
}
CUresult cuModuleLoadData(CUmodule* out, const void* image) { return cuModuleLoadDataEx(out, image, 0, nullptr, nullptr); }
CUresult cuModuleLoadFatBinary(CUmodule* out, const void* image) { return cuModuleLoadData(out, image); }
CUresult cuModuleLoad(CUmodule* out, const char* path) {
  std::string data;
  if (!path) return CUDA_ERROR_INVALID_VALUE;
  if (!read_file(path, &data)) return CUDA_ERROR_FILE_NOT_FOUND;
  data.append(sizeof(FatHeader), '\0');  // terminates PTX, and makes even a tiny file long enough for the format checks
  return cuModuleLoadData(out, data.data());
}
CUresult cuModuleUnload(CUmodule m) { return m ? done(gwModuleUnload(module_handle(m))) : CUDA_ERROR_INVALID_HANDLE; }
CUresult cuModuleGetFunction(CUfunction* out, CUmodule m, const char* name) {
  gwFunction f;
  if (!out || !name) return CUDA_ERROR_INVALID_VALUE;
  if (!m) return CUDA_ERROR_INVALID_HANDLE;
  const gwResult r = gwModuleGetFunction(&f, module_handle(m), name);
  if (r == GW_OK) *out = reinterpret_cast<CUfunction>(f);
  return done(r);
}
CUresult cuModuleGetGlobal(CUdeviceptr* out, size_t* bytes, CUmodule m, const char* name) {
  void* p;
  size_t n;
  if (!name) return CUDA_ERROR_INVALID_VALUE;
  if (!m) return CUDA_ERROR_INVALID_HANDLE;
  const gwResult r = gwModuleGetGlobal(&p, &n, module_handle(m), name);
  if (r != GW_OK) return done(r);
  if (out) *out = address(p);
  if (bytes) *bytes = n;
  return CUDA_SUCCESS;
}

// The linker collects PTX. cuLinkComplete packs it into a container, and loading that links it.
CUresult cuLinkCreate(unsigned, CUjit_option*, void**, CUlinkState* out) {
  if (!out) return CUDA_ERROR_INVALID_VALUE;
  *out = new CUlinkState_st;
  return CUDA_SUCCESS;
}
CUresult cuLinkAddData(CUlinkState s, CUjitInputType type, void* data, size_t size, const char*, unsigned, CUjit_option*, void**) {
  if (!s) return CUDA_ERROR_INVALID_HANDLE;
  if (!data || !size) return CUDA_ERROR_INVALID_VALUE;
  std::vector<std::string> texts;
  if (size >= sizeof(FatHeader) && static_cast<const FatHeader*>(data)->magic == kContainerMagic) texts = extract_all_ptx(data);
  else if (type == CU_JIT_INPUT_PTX) texts.emplace_back(static_cast<const char*>(data), strnlen(static_cast<const char*>(data), size));
  if (texts.empty()) return CUDA_ERROR_NO_BINARY_FOR_GPU;
  for (std::string& t : texts) {
    t.push_back('\0');
    s->images.push_back({kEntryPtx, 70, std::move(t)});
  }
  return CUDA_SUCCESS;
}
CUresult cuLinkAddFile(CUlinkState s, CUjitInputType type, const char* path, unsigned n, CUjit_option* options, void** values) {
  std::string data;
  if (!path) return CUDA_ERROR_INVALID_VALUE;
  if (!read_file(path, &data)) return CUDA_ERROR_FILE_NOT_FOUND;
  return cuLinkAddData(s, type, data.data(), data.size(), path, n, options, values);
}
CUresult cuLinkComplete(CUlinkState s, void** out, size_t* bytes) {
  if (!s) return CUDA_ERROR_INVALID_HANDLE;
  if (!out || s->images.empty()) return CUDA_ERROR_INVALID_VALUE;
  s->output = pack_fat_binary(s->images);
  *out = s->output.data();
  if (bytes) *bytes = s->output.size();
  return CUDA_SUCCESS;
}
CUresult cuLinkDestroy(CUlinkState s) {
  delete s;
  return CUDA_SUCCESS;
}

// ---- launches ----------------------------------------------------------------------------------------------------------------------------------------------

CUresult cuLaunchKernel(CUfunction f, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned shared, CUstream stream,
                        void** params, void** extra) {
  if (!f) return CUDA_ERROR_INVALID_HANDLE;
  if (params && extra) return CUDA_ERROR_INVALID_VALUE;
  const gwDim3 grid{gx, gy, gz}, block{bx, by, bz};
  if (!extra) return done(gwLaunchArgs(function_of(f), grid, block, shared, params, stream_of(stream)));
  const void* buffer = nullptr;
  size_t bytes = 0;
  for (void** e = extra; e[0] != CU_LAUNCH_PARAM_END; e += 2) {
    if (e[0] == CU_LAUNCH_PARAM_BUFFER_POINTER) buffer = e[1];
    else if (e[0] == CU_LAUNCH_PARAM_BUFFER_SIZE) bytes = *static_cast<const size_t*>(e[1]);
    else return CUDA_ERROR_INVALID_VALUE;
  }
  return done(gwLaunch(function_of(f), grid, block, shared, buffer, bytes, stream_of(stream)));
}
CUresult cuLaunchHostFunc(CUstream s, CUhostFn fn, void* user) { return fn ? done(gwLaunchHostFunc(stream_of(s), fn, user)) : CUDA_ERROR_INVALID_VALUE; }
CUresult cuFuncGetAttribute(int* value, CUfunction_attribute attribute, CUfunction f) {
  if (!f) return CUDA_ERROR_INVALID_HANDLE;
  if (!value) return CUDA_ERROR_INVALID_VALUE;
  switch (attribute) {
    case CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK: *value = 1024; return CUDA_SUCCESS;
    case CU_FUNC_ATTRIBUTE_PTX_VERSION:
    case CU_FUNC_ATTRIBUTE_BINARY_VERSION: *value = 70; return CUDA_SUCCESS;
    default: return unsupported("attribute " + std::to_string(int(attribute)) + " of cuFuncGetAttribute");
  }
}
CUresult cuFuncSetCacheConfig(CUfunction f, CUfunc_cache) { return f ? CUDA_SUCCESS : CUDA_ERROR_INVALID_HANDLE; }

// ---- memory --------------------------------------------------------------------------------------------------------------------------------------------------

CUresult cuMemGetInfo(size_t* free_bytes, size_t* total) {
  uint64_t f = 0, t = 0;
  const gwResult r = gwMemGetInfo(&f, &t);
  if (r != GW_OK) return done(r);
  if (free_bytes) *free_bytes = f;
  if (total) *total = t;
  return CUDA_SUCCESS;
}
CUresult cuMemAlloc(CUdeviceptr* out, size_t bytes) { return allocate(reinterpret_cast<void**>(out), bytes, GW_MEM_DEVICE, Memory::Device, 0); }
CUresult cuMemAllocManaged(CUdeviceptr* out, size_t bytes, unsigned flags) {
  return allocate(reinterpret_cast<void**>(out), bytes, GW_MEM_MANAGED, Memory::Managed, flags);
}
CUresult cuMemHostAlloc(void** out, size_t bytes, unsigned flags) { return allocate(out, bytes, GW_MEM_HOST, Memory::Pinned, flags); }
CUresult cuMemAllocHost(void** out, size_t bytes) { return cuMemHostAlloc(out, bytes, 0); }
CUresult cuMemAllocPitch(CUdeviceptr* out, size_t* pitch, size_t width, size_t height, unsigned element) {
  if (!pitch || (element != 4 && element != 8 && element != 16)) return CUDA_ERROR_INVALID_VALUE;
  *pitch = (width + 63) & ~size_t(63);
  return cuMemAlloc(out, *pitch * height);
}
CUresult cuMemFree(CUdeviceptr p) { return release(pointer(p)); }
CUresult cuMemFreeHost(void* p) { return release(p); }
CUresult cuMemHostRegister(void* p, size_t bytes, unsigned flags) {
  const gwResult r = gwMemRegister(p, bytes);
  if (r == GW_OK) MemoryKinds::get().add(p, Memory::Pinned, flags);
  return done(r);
}
CUresult cuMemHostUnregister(void* p) {
  const gwResult r = gwMemUnregister(p);
  if (r == GW_OK) MemoryKinds::get().remove(p);
  return done(r);
}
CUresult cuMemHostGetDevicePointer(CUdeviceptr* out, void* p, unsigned flags) {
  if (!out || flags || MemoryKinds::get().of(p).kind != Memory::Pinned) return CUDA_ERROR_INVALID_VALUE;
  *out = address(p);
  return CUDA_SUCCESS;
}
CUresult cuMemGetAddressRange(CUdeviceptr* base, size_t* size, CUdeviceptr p) {
  void* b;
  size_t n;
  if (gwMemGetRange(pointer(p), &b, &n) != GW_OK) return CUDA_ERROR_NOT_FOUND;
  if (base) *base = address(b);
  if (size) *size = n;
  return CUDA_SUCCESS;
}
CUresult cuPointerGetAttribute(void* data, CUpointer_attribute attribute, CUdeviceptr p) {
  if (!data) return CUDA_ERROR_INVALID_VALUE;
  void* base;
  size_t bytes;
  if (gwMemGetRange(pointer(p), &base, &bytes) != GW_OK) return CUDA_ERROR_INVALID_VALUE;  // not known to CUDA
  const Memory kind = MemoryKinds::get().of(pointer(p)).kind;
  switch (attribute) {
    case CU_POINTER_ATTRIBUTE_CONTEXT: *static_cast<CUcontext*>(data) = &g_primary; break;
    case CU_POINTER_ATTRIBUTE_MEMORY_TYPE: *static_cast<unsigned*>(data) = kind == Memory::Pinned ? CU_MEMORYTYPE_HOST : CU_MEMORYTYPE_DEVICE; break;
    case CU_POINTER_ATTRIBUTE_DEVICE_POINTER: *static_cast<CUdeviceptr*>(data) = p; break;
    case CU_POINTER_ATTRIBUTE_HOST_POINTER:
      if (kind == Memory::Device) return CUDA_ERROR_INVALID_VALUE;
      *static_cast<void**>(data) = pointer(p);
      break;
    case CU_POINTER_ATTRIBUTE_IS_MANAGED: *static_cast<unsigned*>(data) = kind == Memory::Managed; break;
    case CU_POINTER_ATTRIBUTE_DEVICE_ORDINAL: *static_cast<int*>(data) = 0; break;
    case CU_POINTER_ATTRIBUTE_RANGE_START_ADDR: *static_cast<CUdeviceptr*>(data) = address(base); break;
    case CU_POINTER_ATTRIBUTE_RANGE_SIZE: *static_cast<size_t*>(data) = bytes; break;
    default: return unsupported("attribute " + std::to_string(int(attribute)) + " of cuPointerGetAttribute");
  }
  return CUDA_SUCCESS;
}

// ---- copies and fills ----------------------------------------------------------------------------------------------------------------------------------------

CUresult cuMemcpy(CUdeviceptr dst, CUdeviceptr src, size_t n) { return done(gwMemcpy(pointer(dst), pointer(src), n, GW_STREAM_BLOCKING)); }
CUresult cuMemcpyAsync(CUdeviceptr dst, CUdeviceptr src, size_t n, CUstream s) { return done(gwMemcpy(pointer(dst), pointer(src), n, stream_of(s))); }
CUresult cuMemcpyHtoD(CUdeviceptr dst, const void* src, size_t n) { return done(gwMemcpyFromHost(pointer(dst), src, n, nullptr)); }
CUresult cuMemcpyDtoH(void* dst, CUdeviceptr src, size_t n) { return done(gwMemcpy(dst, pointer(src), n, GW_STREAM_BLOCKING)); }
CUresult cuMemcpyDtoD(CUdeviceptr dst, CUdeviceptr src, size_t n) { return done(gwMemcpy(pointer(dst), pointer(src), n, nullptr)); }
CUresult cuMemcpyHtoDAsync(CUdeviceptr dst, const void* src, size_t n, CUstream s) { return done(gwMemcpy(pointer(dst), src, n, stream_of(s))); }
CUresult cuMemcpyDtoHAsync(void* dst, CUdeviceptr src, size_t n, CUstream s) { return done(gwMemcpy(dst, pointer(src), n, stream_of(s))); }
CUresult cuMemcpyDtoDAsync(CUdeviceptr dst, CUdeviceptr src, size_t n, CUstream s) { return done(gwMemcpy(pointer(dst), pointer(src), n, stream_of(s))); }
CUresult cuMemcpy2D(const CUDA_MEMCPY2D* c) { return copy_2d(c, GW_STREAM_BLOCKING); }
CUresult cuMemcpy2DUnaligned(const CUDA_MEMCPY2D* c) { return copy_2d(c, GW_STREAM_BLOCKING); }
CUresult cuMemcpy2DAsync(const CUDA_MEMCPY2D* c, CUstream s) { return copy_2d(c, stream_of(s)); }
CUresult cuMemsetD8(CUdeviceptr p, unsigned char v, size_t n) { return done(gwMemset(pointer(p), v, 1, n, nullptr)); }
CUresult cuMemsetD16(CUdeviceptr p, unsigned short v, size_t n) { return done(gwMemset(pointer(p), v, 2, n, nullptr)); }
CUresult cuMemsetD32(CUdeviceptr p, unsigned v, size_t n) { return done(gwMemset(pointer(p), v, 4, n, nullptr)); }
CUresult cuMemsetD8Async(CUdeviceptr p, unsigned char v, size_t n, CUstream s) { return done(gwMemset(pointer(p), v, 1, n, stream_of(s))); }
CUresult cuMemsetD16Async(CUdeviceptr p, unsigned short v, size_t n, CUstream s) { return done(gwMemset(pointer(p), v, 2, n, stream_of(s))); }
CUresult cuMemsetD32Async(CUdeviceptr p, unsigned v, size_t n, CUstream s) { return done(gwMemset(pointer(p), v, 4, n, stream_of(s))); }
CUresult cuMemsetD2D8(CUdeviceptr p, size_t pitch, unsigned char v, size_t w, size_t h) { return fill_2d(p, pitch, v, 1, w, h); }
CUresult cuMemsetD2D16(CUdeviceptr p, size_t pitch, unsigned short v, size_t w, size_t h) { return fill_2d(p, pitch, v, 2, w, h); }
CUresult cuMemsetD2D32(CUdeviceptr p, size_t pitch, unsigned v, size_t w, size_t h) { return fill_2d(p, pitch, v, 4, w, h); }

// ---- streams and events ----------------------------------------------------------------------------------------------------------------------------------------

CUresult cuStreamCreate(CUstream* out, unsigned flags) {
  gwStream s;
  if (!out || flags > CU_STREAM_NON_BLOCKING) return CUDA_ERROR_INVALID_VALUE;
  const gwResult r = gwStreamCreate(&s);
  if (r == GW_OK) *out = reinterpret_cast<CUstream>(s);
  return done(r);
}
CUresult cuStreamCreateWithPriority(CUstream* out, unsigned flags, int) { return cuStreamCreate(out, flags); }  // a priority is a hint
CUresult cuStreamDestroy(CUstream s) { return stream_of(s) ? done(gwStreamDestroy(stream_of(s))) : CUDA_ERROR_INVALID_HANDLE; }
CUresult cuStreamSynchronize(CUstream s) { return done(gwStreamSync(stream_of(s))); }
CUresult cuStreamQuery(CUstream s) { return done(gwStreamQuery(stream_of(s))); }
CUresult cuStreamWaitEvent(CUstream s, CUevent e, unsigned flags) {
  return flags ? CUDA_ERROR_INVALID_VALUE : done(gwStreamWaitEvent(stream_of(s), event_of(e)));
}
CUresult cuStreamAddCallback(CUstream s, CUstreamCallback fn, void* user, unsigned flags) {
  struct Call { CUstreamCallback fn; CUstream stream; void* user; };
  if (!fn || flags) return CUDA_ERROR_INVALID_VALUE;
  auto call = std::make_unique<Call>(Call{fn, s, user});
  const auto run = [](void* p) {
    const std::unique_ptr<Call> c(static_cast<Call*>(p));
    c->fn(c->stream, done(gwPeekError()), c->user);
  };
  const gwResult r = gwLaunchHostFunc(stream_of(s), run, call.get());
  if (r == GW_OK) call.release();
  return done(r);
}
CUresult cuEventCreate(CUevent* out, unsigned flags) {
  gwEvent e;
  if (!out) return CUDA_ERROR_INVALID_VALUE;
  if (flags & CU_EVENT_INTERPROCESS) return unsupported("CU_EVENT_INTERPROCESS");
  const gwResult r = gwEventCreate(&e, flags & CU_EVENT_DISABLE_TIMING ? GW_EVENT_NO_TIMING : GW_EVENT_DEFAULT);
  if (r == GW_OK) *out = reinterpret_cast<CUevent>(e);
  return done(r);
}
CUresult cuEventDestroy(CUevent e) { return done(gwEventDestroy(event_of(e))); }
CUresult cuEventRecord(CUevent e, CUstream s) { return done(gwEventRecord(event_of(e), stream_of(s))); }
CUresult cuEventQuery(CUevent e) { return done(gwEventQuery(event_of(e))); }
CUresult cuEventSynchronize(CUevent e) { return done(gwEventSync(event_of(e))); }
CUresult cuEventElapsedTime(float* ms, CUevent start, CUevent end) {
  uint64_t ns = 0;
  if (!ms) return CUDA_ERROR_INVALID_VALUE;
  const gwResult r = gwEventElapsedNs(event_of(start), event_of(end), &ns);
  if (r == GW_OK) *ms = float(double(ns) * 1e-6);
  return done(r);
}

// ---- names without the suffix -----------------------------------------------------------------------------------------------------------------------------------
// Programs compiled against cuda.h ask for cuMemAlloc_v2; some loaders look up both names.
#define GW_OLD_NAME(name) __asm__(".globl " #name "\n.set " #name ", " #name "_v2");
GW_OLD_NAME(cuDeviceTotalMem) GW_OLD_NAME(cuCtxCreate) GW_OLD_NAME(cuCtxDestroy) GW_OLD_NAME(cuCtxPushCurrent) GW_OLD_NAME(cuCtxPopCurrent)
GW_OLD_NAME(cuDevicePrimaryCtxRelease) GW_OLD_NAME(cuDevicePrimaryCtxReset) GW_OLD_NAME(cuDevicePrimaryCtxSetFlags) GW_OLD_NAME(cuModuleGetGlobal)
GW_OLD_NAME(cuMemGetInfo) GW_OLD_NAME(cuMemAlloc) GW_OLD_NAME(cuMemAllocPitch) GW_OLD_NAME(cuMemFree) GW_OLD_NAME(cuMemGetAddressRange)
GW_OLD_NAME(cuMemAllocHost) GW_OLD_NAME(cuMemHostGetDevicePointer) GW_OLD_NAME(cuMemHostRegister) GW_OLD_NAME(cuMemcpyHtoD) GW_OLD_NAME(cuMemcpyDtoH)
GW_OLD_NAME(cuMemcpyDtoD) GW_OLD_NAME(cuMemcpyHtoDAsync) GW_OLD_NAME(cuMemcpyDtoHAsync) GW_OLD_NAME(cuMemcpyDtoDAsync) GW_OLD_NAME(cuMemcpy2D)
GW_OLD_NAME(cuMemcpy2DUnaligned) GW_OLD_NAME(cuMemcpy2DAsync) GW_OLD_NAME(cuMemsetD8) GW_OLD_NAME(cuMemsetD16) GW_OLD_NAME(cuMemsetD32)
GW_OLD_NAME(cuMemsetD2D8) GW_OLD_NAME(cuMemsetD2D16) GW_OLD_NAME(cuMemsetD2D32) GW_OLD_NAME(cuStreamDestroy) GW_OLD_NAME(cuEventDestroy)
GW_OLD_NAME(cuLinkCreate) GW_OLD_NAME(cuLinkAddData) GW_OLD_NAME(cuLinkAddFile)
