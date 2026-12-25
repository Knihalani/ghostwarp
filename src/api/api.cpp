// The C API as a thin layer over rt::Device, rt::arena_* and jit::Program. Argument checks and handle bookkeeping only.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/cpu.h"
#include "base/env.h"
#include "base/status.h"
#include "base/thread_table.h"
#include "ghostwarp/ghostwarp.h"
#include "jit/engine.h"
#include "planner/planner.h"
#include "runtime/arena.h"
#include "runtime/device.h"
#include "runtime/fork.h"
#include "runtime/pool.h"
#include "runtime/stream_handles.h"
#include "runtime/trace.h"

using namespace gw;

struct gwFunction_st { jit::Kernel* kernel; gwModule module; std::atomic<uint32_t> contract; };
struct gwModule_st {
  std::shared_ptr<jit::Program> program;
  uint32_t contract = 0;
  std::mutex mu;
  std::unordered_map<std::string, std::unique_ptr<gwFunction_st>> functions;
};
struct gwStream_st { rt::StreamId id; };

namespace {

struct Stub { gwModule module; std::string name; std::atomic<gwFunction> function{nullptr}; };
struct Stubs { std::shared_mutex mu; std::unordered_map<const void*, std::unique_ptr<Stub>> map; };
Stubs& stubs() { static Stubs* s = new Stubs; return *s; }
// The functions of the stubs that this thread launched last. Out of date as soon as any registration changes.
std::atomic<uint32_t> g_stub_generation{0};
struct RecentStubs {
  struct Entry { const void* key = nullptr; gwFunction function = nullptr; uint32_t generation = 0; } entries[64];
  Entry& entry(const void* key) { return entries[(uintptr_t(key) * 0x9E3779B97F4A7C15ull) >> 58]; }
};
std::atomic<uint32_t>& process_contract() { static std::atomic<uint32_t> c{config().contract}; return c; }

rt::Device& device() {
  static rt::Device& d = [] () -> rt::Device& { rt::Device& x = rt::Device::get(); x.set_executor(planner::make_executor()); return x; }();
  return d;
}
bool blocking(gwStream s) { return s == GW_STREAM_BLOCKING; }
rt::CopyMode copy_mode(gwStream s) { return blocking(s) ? rt::CopyMode::Blocking : rt::CopyMode::Async; }
rt::StreamId id(gwStream s) { return s && !blocking(s) ? s->id : 0; }
// Waits for all operations, also with GW_LAZY_SYNC=1. Returns the sticky error.
gwResult finish_everything() { return device().host_access({}, GW_READ); }
gwResult fail(gwResult r, const char* why) { set_error_detail(why); return r; }
gwResult fail(const Error& e) { return set_error(e); }
#define GW_REQUIRE(cond) if (!(cond)) return fail(GW_ERROR_INVALID_VALUE, "requirement failed: " #cond)
// The first line of every function: nothing works in a child process whose parent has used the engine.
#define GW_ALIVE if (rt::engine_lost()) return fail(GW_ERROR_NOT_INITIALIZED, "this process was forked after ghostwarp had started; the child cannot use it")
// The first line of every function that submits or waits.
#define GW_PERMITTED GW_ALIVE; if (!rt::api_permitted()) return fail(GW_ERROR_NOT_PERMITTED, "called from a parallel region, a host function or a native operation")

uint32_t effective(gwFunction f, uint32_t per_launch) {
  return per_launch == uint32_t(GW_CONTRACT_INHERIT) ? f->contract.load(std::memory_order_relaxed) : per_launch & GW_CONTRACT_ALL;
}

gwResult load(gwModule* out, std::span<const std::string_view> images, const gwModuleOptions* o) {
  uint32_t c = o ? o->contract : uint32_t(GW_CONTRACT_INHERIT);
  if (c == uint32_t(GW_CONTRACT_INHERIT)) c = process_contract();
  auto p = jit::Program::load(images, {c, o && o->eager});
  if (!p.ok()) return fail(p.error());
  *out = new gwModule_st{*p, c, {}, {}};
  return GW_OK;
}
// One launch in any of its API forms. Parameters come packed or as a pointer each.
struct Request {
  gwFunction f;
  Dim3 grid, block;
  uint32_t dynamic_shared = 0;
  const void* packed = nullptr;
  size_t bytes = 0;
  void* const* args = nullptr;
  gwStream stream = nullptr;
  uint32_t contract = uint32_t(GW_CONTRACT_INHERIT);
  const void* stub = nullptr;
};
gwResult launch(const Request& r) {
  GW_PERMITTED;
  GW_REQUIRE(r.f);
  const uint32_t contract = effective(r.f, r.contract);
  auto p = r.f->kernel->plan(r.grid, r.block, r.dynamic_shared, contract);
  if (!p.ok()) return fail(p.error());
  if (r.args || r.f->kernel->info().params.empty()) return device().launch_args(*p, r.grid, r.args, id(r.stream), contract, r.stub);
  GW_REQUIRE(r.packed && r.bytes >= r.f->kernel->info().param_bytes);
  return device().launch(*p, r.grid, r.packed, r.bytes, id(r.stream), contract);
}
// Exact extents run with one thread per block: the global id is the block id, and the back ends iterate over global ids anyway.
gwResult launch_extent(Request r) {
  GW_REQUIRE(r.f);
  const KernelInfo& k = r.f->kernel->info();
  if (!k.extent_free || !k.free_iteration_space()) {
    return fail(GW_ERROR_INVALID_CONFIGURATION, "the kernel depends on its block: exact-extent launches need a free iteration space");
  }
  r.block = {1, 1, 1};
  return launch(r);
}

}  // namespace

extern "C" {

gwResult gwPeekError(void) { return device().sticky_error(); }
gwResult gwResetErrors(void) { GW_PERMITTED; return device().reset_errors(); }

gwResult gwSetContract(uint32_t bits) { GW_REQUIRE((bits & ~uint32_t(GW_CONTRACT_ALL)) == 0); process_contract() = bits; return GW_OK; }
uint32_t gwGetContract(void) { return process_contract(); }
gwResult gwFunctionSetContract(gwFunction f, uint32_t bits) {
  GW_REQUIRE(f && (bits & ~uint32_t(GW_CONTRACT_ALL)) == 0);
  if (((bits & GW_CONTRACT_FMA) != 0) != f->kernel->info().contracted) return fail(GW_ERROR_INVALID_VALUE, "GW_CONTRACT_FMA is fixed when the module is loaded");
  GW_PERMITTED;
  if (f->contract.exchange(bits) != bits) device().drop_fast_plans(f->kernel);
  return GW_OK;
}

gwResult gwDeviceGetInfo(gwDeviceInfo* out) {
  GW_REQUIRE(out && out->struct_size == sizeof(gwDeviceInfo));
  const CpuCaps& c = cpu();
  const rt::ArenaStats a = rt::arena_stats();
  std::snprintf(out->name, sizeof out->name, "ghostwarp %s x%u", isa_name(isa()), rt::num_slots());
  out->cores = rt::num_slots(); out->warp_width = 32; out->simd_bits = isa() >= Isa::Avx512Base ? 512 : isa() == Isa::Avx2 ? 256 : 128;
  out->has_amx = isa() == Isa::Amx; out->has_avx512 = isa() >= Isa::Avx512Base; out->has_avx512_fp16 = use_fp16();
  out->mem_total = a.limit; out->mem_free = a.limit > a.live ? a.limit - a.live : 0; out->l2_bytes = c.l2; out->l3_bytes = c.l3;
  return GW_OK;
}

gwResult gwMemAlloc(void** out, size_t bytes, uint32_t flags) {
  GW_REQUIRE(out && (flags & ~uint32_t(GW_MEM_HOST | GW_MEM_MANAGED | GW_MEM_ZERO)) == 0);
  GW_ALIVE;
  void* p = bytes ? rt::arena_alloc(bytes, flags) : nullptr;
  if (bytes && !p && rt::api_permitted()) {  // memory whose release is still pending may be enough
    if (gwResult r = finish_everything()) return r;
    p = rt::arena_alloc(bytes, flags);
  }
  if (bytes && !p) return fail(GW_ERROR_OUT_OF_MEMORY, "allocation refused");
  if (config().lazy_sync && (flags & (GW_MEM_HOST | GW_MEM_MANAGED)) && rt::api_permitted()) device().flush();  // from now on a sync may have something to show
  *out = p;
  return GW_OK;
}
gwResult gwMemFreeAsync(void* p, gwStream s) {
  if (!p) return GW_OK;
  GW_PERMITTED;
  return device().free_async(p, id(s));
}
gwResult gwMemFree(void* p) { return gwMemFreeAsync(p, nullptr); }
gwResult gwMemGetRange(const void* p, void** base, size_t* bytes) {
  const Range r = rt::arena_range(uintptr_t(p));
  if (!r.size()) return fail(GW_ERROR_INVALID_VALUE, "pointer is in no known allocation");
  if (base) *base = reinterpret_cast<void*>(r.lo);
  if (bytes) *bytes = r.size();
  return GW_OK;
}
gwResult gwMemGetInfo(uint64_t* free_bytes, uint64_t* total_bytes) {
  const rt::ArenaStats a = rt::arena_stats();
  if (free_bytes) *free_bytes = a.limit > a.live ? a.limit - a.live : 0;
  if (total_bytes) *total_bytes = a.limit;
  return GW_OK;
}
gwResult gwMemRegister(void* p, size_t bytes) { GW_ALIVE; return rt::arena_register(p, bytes, GW_MEM_HOST); }
gwResult gwMemUnregister(void* p) {
  GW_PERMITTED;
  GW_REQUIRE(p);
  if (gwResult r = device().unregister_async(p, 0)) return r;
  return device().sync_all();
}
gwResult gwMemUnregisterAsync(void* p, gwStream s) { GW_PERMITTED; GW_REQUIRE(p); return device().unregister_async(p, id(s)); }

gwResult gwMemcpy(void* dst, const void* src, size_t bytes, gwStream s) {
  if (!bytes) return GW_OK;
  GW_PERMITTED;
  GW_REQUIRE(dst && src);
  return device().copy(dst, src, bytes, id(s), copy_mode(s));
}
gwResult gwMemcpyFromHost(void* dst, const void* src, size_t bytes, gwStream s) {
  if (!bytes) return GW_OK;
  GW_PERMITTED;
  GW_REQUIRE(dst && src);
  return device().copy(dst, src, bytes, id(s), blocking(s) ? rt::CopyMode::Blocking : rt::CopyMode::HostSource);
}
gwResult gwMemcpy2D(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, gwStream s) {
  if (!width || !height) return GW_OK;
  GW_PERMITTED;
  GW_REQUIRE(dst && src && dpitch >= width && spitch >= width);
  return device().copy2d(dst, dpitch, src, spitch, width, height, id(s), copy_mode(s));
}
gwResult gwMemset(void* dst, uint32_t value, uint32_t value_bytes, size_t count, gwStream s) {
  GW_PERMITTED;
  GW_REQUIRE(value_bytes == 1 || value_bytes == 2 || value_bytes == 4);
  GW_REQUIRE(!count || (dst && uintptr_t(dst) % value_bytes == 0));
  return count ? device().set(dst, value, value_bytes, count, id(s), blocking(s)) : GW_OK;
}
gwResult gwHostAccess(void* p, size_t bytes, uint32_t mode) {
  GW_PERMITTED;
  GW_REQUIRE((mode & GW_READ_WRITE) != 0 && (mode & ~uint32_t(GW_READ_WRITE | GW_HOST_KEEP)) == 0);
  return bytes ? device().host_access({uintptr_t(p), uintptr_t(p) + bytes}, mode) : GW_OK;
}

gwResult gwStreamCreate(gwStream* out) {
  GW_PERMITTED;
  GW_REQUIRE(out);
  rt::StreamId i;
  if (gwResult r = device().stream_create(&i)) return r;
  *out = new gwStream_st{i};
  rt::bind_stream_handle(i, *out);
  return GW_OK;
}
gwResult gwStreamDestroy(gwStream s) {
  GW_PERMITTED;
  GW_REQUIRE(s && !blocking(s));
  rt::bind_stream_handle(s->id, nullptr);
  const gwResult r = device().stream_destroy(s->id);
  delete s;
  return r;
}
gwResult gwStreamFlush(gwStream) { GW_PERMITTED; return device().flush(); }
gwResult gwStreamSync(gwStream s) { GW_PERMITTED; return device().sync(id(s)); }
gwResult gwStreamQuery(gwStream s) { GW_PERMITTED; return device().query(id(s)); }
gwResult gwDeviceSync(void) { GW_PERMITTED; return device().sync_all(); }
gwResult gwStreamEpoch(gwStream s, uint64_t* submitted, uint64_t* completed) { return device().stream_epoch(id(s), submitted, completed); }
gwResult gwStreamWaitEvent(gwStream s, gwEvent e) { GW_PERMITTED; GW_REQUIRE(e); return device().event_wait(id(s), e); }
gwResult gwLaunchHostFunc(gwStream s, void (*fn)(void*), void* user) { GW_PERMITTED; GW_REQUIRE(fn); return device().host_fn(fn, user, id(s)); }

gwResult gwEventCreate(gwEvent* out, uint32_t flags) { GW_PERMITTED; GW_REQUIRE(out); return device().event_create(out, flags); }
gwResult gwEventDestroy(gwEvent e) { GW_PERMITTED; GW_REQUIRE(e); return device().event_destroy(e); }
gwResult gwEventRecord(gwEvent e, gwStream s) { GW_PERMITTED; GW_REQUIRE(e); return device().event_record(e, id(s)); }
gwResult gwEventQuery(gwEvent e) { GW_PERMITTED; GW_REQUIRE(e); return device().event_query(e); }
gwResult gwEventSync(gwEvent e) { GW_PERMITTED; GW_REQUIRE(e); return device().event_sync(e); }
gwResult gwEventElapsedNs(gwEvent a, gwEvent b, uint64_t* ns) { GW_REQUIRE(a && b && ns); return device().event_elapsed_ns(a, b, ns); }

gwResult gwModuleLinkData(gwModule* out, const void* const* images, const size_t* bytes, uint32_t n, const gwModuleOptions* opts) {
  GW_ALIVE;
  GW_REQUIRE(out && images && bytes && n);
  std::vector<std::string_view> v;
  for (uint32_t i = 0; i < n; i++) { GW_REQUIRE(images[i]); v.emplace_back(static_cast<const char*>(images[i]), bytes[i]); }
  return load(out, v, opts);
}
gwResult gwModuleLoadData(gwModule* out, const void* image, size_t bytes, const gwModuleOptions* opts) { return gwModuleLinkData(out, &image, &bytes, 1, opts); }
gwResult gwModuleUnload(gwModule m) {
  GW_PERMITTED;
  GW_REQUIRE(m);
  const gwResult r = finish_everything();
  for (auto& [name, f] : m->functions) device().forget_kernel_plans(f->kernel);  // also tells the planner, through its executor
  {
    Stubs& s = stubs();
    std::unique_lock g(s.mu);
    std::erase_if(s.map, [&](auto& kv) { return kv.second->module == m; });
    g_stub_generation++;
  }
  delete m;
  return r;
}
gwResult gwModuleGetFunction(gwFunction* out, gwModule m, const char* name) {
  GW_ALIVE;
  GW_REQUIRE(out && m && name);
  std::lock_guard g(m->mu);
  auto it = m->functions.find(name);
  if (it == m->functions.end()) {
    auto k = m->program->kernel(name);
    if (!k.ok()) return fail(k.error());
    it = m->functions.emplace(name, new gwFunction_st{*k, m, m->contract}).first;
  }
  *out = it->second.get();
  return GW_OK;
}
gwResult gwModuleListFunctions(gwModule m, const char** names, uint32_t* n) {
  GW_REQUIRE(m && n && (names || !*n));
  auto all = m->program->kernel_names();
  for (uint32_t i = 0; i < std::min<size_t>(*n, all.size()); i++) names[i] = all[i].c_str();
  *n = uint32_t(all.size());
  return GW_OK;
}
gwResult gwModuleGetGlobal(void** p, size_t* bytes, gwModule m, const char* name) {
  GW_REQUIRE(m && name);
  auto g = m->program->global(name);
  if (!g.ok()) return fail(g.error());
  if (p) *p = g->address;
  if (bytes) *bytes = g->size;
  return GW_OK;
}
gwResult gwModuleBindGlobal(gwModule m, const char* name, void* storage, size_t bytes, uint32_t flags) {
  GW_REQUIRE(m && name && storage && (flags == GW_MEM_DEVICE || flags == GW_MEM_MANAGED));
  return m->program->bind_global(name, storage, bytes, flags);
}
gwResult gwFunctionGetParams(gwFunction f, gwParamInfo* out, uint32_t* n, uint32_t* total_bytes) {
  GW_REQUIRE(f && n && (out || !*n));
  const KernelInfo& k = f->kernel->info();
  for (uint32_t i = 0; i < std::min<size_t>(*n, k.params.size()); i++) {
    const ParamInfo& p = k.params[i];
    out[i] = {uint8_t(p.kind), uint8_t(p.align), uint16_t(p.size), p.offset};
  }
  *n = uint32_t(k.params.size());
  if (total_bytes) *total_bytes = k.param_bytes;
  return GW_OK;
}
gwResult gwFunctionGetFlags(gwFunction f, uint32_t* flags) {
  GW_REQUIRE(f && flags);
  const KernelInfo& k = f->kernel->info();
  *flags = (k.uses_barrier ? GW_FUNC_USES_BARRIER : 0) | (k.uses_shared ? GW_FUNC_USES_SHARED : 0) |
           (k.uses_warp_ops ? GW_FUNC_USES_WARP_OPS : 0) | (k.uses_atomics ? GW_FUNC_USES_ATOMICS : 0) |
           (k.extent_free && k.free_iteration_space() ? GW_FUNC_EXACT_RANGE_OK : 0);
  return GW_OK;
}

gwResult gwLaunch(gwFunction f, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, const void* args, size_t bytes, gwStream s) {
  return launch({.f = f, .grid = grid, .block = block, .dynamic_shared = dynamic_shared, .packed = args, .bytes = bytes, .stream = s});
}
gwResult gwLaunchArgs(gwFunction f, gwDim3 grid, gwDim3 block, uint32_t dynamic_shared, void* const* args, gwStream s) {
  return launch({.f = f, .grid = grid, .block = block, .dynamic_shared = dynamic_shared, .args = args, .stream = s});
}
gwResult gwLaunchRange(gwFunction f, gwDim3 extent, const void* args, size_t bytes, gwStream s) {
  return launch_extent({.f = f, .grid = extent, .packed = args, .bytes = bytes, .stream = s});
}
gwResult gwLaunchEx(const gwLaunchDesc* d) {
  GW_REQUIRE(d && d->struct_size == sizeof(gwLaunchDesc) && d->function && (d->flags & ~uint32_t(GW_DESC_EXACT_RANGE)) == 0);
  const Request r{.f = d->function, .grid = d->grid, .block = d->block, .dynamic_shared = d->dynamic_shared, .packed = d->args, .bytes = d->args_bytes,
                  .stream = d->stream, .contract = d->contract};
  return d->flags & GW_DESC_EXACT_RANGE ? launch_extent(r) : launch(r);
}
gwResult gwLaunchNative(gwNativeFn fn, const void* ctx, size_t ctx_bytes, const gwSpan* spans, uint32_t n, gwStream s) {
  GW_PERMITTED;
  GW_REQUIRE(fn && ctx_bytes <= 256 && (ctx || !ctx_bytes) && (spans || !n));
  return device().native(fn, ctx, ctx_bytes, spans, n, id(s));
}
gwResult gwParallelFor(int64_t n, int64_t grain, void (*fn)(void*, int64_t, int64_t, int), void* ctx) {
  GW_REQUIRE(n >= 0 && fn);
  if (!n) return GW_OK;
  device();                          // fn may look for errors, and cannot start the device itself
  struct Loop { int64_t n, per; void (*fn)(void*, int64_t, int64_t, int); void* ctx; };
  const int64_t slots = rt::num_slots(), chunks = std::clamp<int64_t>(n / std::max<int64_t>(grain, 1), 1, 16 * slots);
  Loop loop{n, (n + chunks - 1) / chunks, fn, ctx};
  return rt::fault_code(rt::parallel_for(uint32_t((n + loop.per - 1) / loop.per), 1, [](void* c, uint32_t b, uint32_t e, uint32_t slot) {
    const Loop& l = *static_cast<Loop*>(c);
    l.fn(l.ctx, b * l.per, std::min(l.n, e * l.per), int(slot));
  }, &loop));
}

gwResult gwEnableReports(int on) {
  GW_PERMITTED;
  rt::enable_reports(on != 0);
  if (on) device().drop_fast_plans(nullptr);  // immediate launches leave no report, so there must not be any
  return GW_OK;
}
gwResult gwGetLaunchReport(gwStream s, gwLaunchReport* out) {
  GW_REQUIRE(out && out->struct_size == sizeof(gwLaunchReport));
  return rt::last_report(id(s), out) ? GW_OK : GW_ERROR_NOT_FOUND;
}
const char* gwPassName(uint32_t bit) { auto v = planner::list_passes(); return bit < v.size() ? v[bit].name : nullptr; }
gwResult gwCounterGet(const char* name, uint64_t* value) { GW_REQUIRE(name && value); return rt::counter_find(name, value) ? GW_OK : GW_ERROR_NOT_FOUND; }
gwResult gwCounterResetAll(void) { for (rt::Counter* c = rt::counter_list(); c; c = rt::counter_next(c)) c->reset(); return GW_OK; }
gwResult gwQuiesce(void) {
  GW_PERMITTED;
  const gwResult r = finish_everything();
  jit::Engine::get().wait_idle();
  return r;
}

gwResult gwPrepareExit(void) {
  GW_PERMITTED;
  const gwResult r = finish_everything();
  jit::Engine::get().close();
  return r;
}

gwResult gwRegisterStub(const void* key, gwModule m, const char* name) {
  GW_REQUIRE(key && m && name);
  Stubs& s = stubs();
  std::unique_lock g(s.mu);
  auto& e = s.map[key];
  e.reset(new Stub{m, name});
  g_stub_generation++;
  return GW_OK;
}
gwResult gwStubFunction(const void* key, gwFunction* out) {
  GW_REQUIRE(out);
  Stubs& s = stubs();
  std::shared_lock g(s.mu);
  auto it = s.map.find(key);
  if (it == s.map.end()) return fail(GW_ERROR_INVALID_DEVICE_FUNCTION, "no kernel is registered for this host function");
  gwFunction f = it->second->function.load(std::memory_order_acquire);
  if (!f) {
    if (gwResult r = gwModuleGetFunction(&f, it->second->module, it->second->name.c_str())) return r;
    it->second->function.store(f, std::memory_order_release);
  }
  *out = f;
  return GW_OK;
}
gwResult gwLaunchStub(const void* key, gwDim3 grid, gwDim3 block, uint32_t dyn, void* const* args, gwStream s) {
  GW_ALIVE;
  const uint32_t generation = g_stub_generation.load(std::memory_order_acquire);
  RecentStubs::Entry& recent = ThreadTable<RecentStubs>::get().entry(key);
  gwFunction f = recent.function;
  if (recent.key != key || recent.generation != generation || !f) {
    if (gwResult r = gwStubFunction(key, &f)) return r;
    recent = {key, f, generation};
  }
  return launch({.f = f, .grid = grid, .block = block, .dynamic_shared = dyn, .args = args, .stream = s, .stub = key});
}

}  // extern "C"
