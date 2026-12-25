// Stub. Prototypes: scratchpad runtime/gw_stream.h (log, deferral, asynchronous kick), moonshot-launch-100ns/src/runtime.cpp (recorder, fast path).
#include "runtime/device.h"

namespace gw::rt {
namespace { gwResult todo(const char* what) { return set_error(not_implemented(what)); } }

struct Device::Impl { std::unique_ptr<Executor> executor; };
Device::Device() : p_(new Impl) {}
Device& Device::get() { static Device* d = new Device; return *d; }
void Device::set_executor(std::unique_ptr<Executor> e) { p_->executor = std::move(e); }
gwResult Device::launch(jit::LaunchPlan*, Dim3, const void*, size_t, StreamId, uint32_t) { return todo("Device::launch"); }
gwResult Device::launch_args(jit::LaunchPlan*, Dim3, void* const*, StreamId, uint32_t, const void*) { return todo("Device::launch_args"); }
gwResult Device::native(gwNativeFn, const void*, size_t, const gwSpan*, uint32_t, StreamId) { return todo("Device::native"); }
gwResult Device::copy(void*, const void*, size_t, StreamId, CopyMode) { return todo("Device::copy"); }
gwResult Device::copy2d(void*, size_t, const void*, size_t, size_t, size_t, StreamId, CopyMode) { return todo("Device::copy2d"); }
gwResult Device::set(void*, uint32_t, uint32_t, size_t, StreamId, bool) { return todo("Device::set"); }
gwResult Device::free_async(void*, StreamId) { return todo("Device::free_async"); }
gwResult Device::unregister_async(void*, StreamId) { return todo("Device::unregister_async"); }
gwResult Device::host_fn(void (*)(void*), void*, StreamId) { return todo("Device::host_fn"); }
gwResult Device::stream_create(StreamId*) { return todo("Device::stream_create"); }
gwResult Device::stream_destroy(StreamId) { return todo("Device::stream_destroy"); }
gwResult Device::stream_epoch(StreamId, uint64_t*, uint64_t*) { return todo("Device::stream_epoch"); }
gwResult Device::flush() { return todo("Device::flush"); }
gwResult Device::sync(StreamId) { return todo("Device::sync"); }
gwResult Device::sync_all() { return todo("Device::sync_all"); }
gwResult Device::query(StreamId) { return todo("Device::query"); }
gwResult Device::host_access(Range, uint32_t) { return todo("Device::host_access"); }
gwResult Device::event_create(gwEvent*, uint32_t) { return todo("Device::event_create"); }
gwResult Device::event_destroy(gwEvent) { return todo("Device::event_destroy"); }
gwResult Device::event_record(gwEvent, StreamId) { return todo("Device::event_record"); }
gwResult Device::event_query(gwEvent) { return todo("Device::event_query"); }
gwResult Device::event_sync(gwEvent) { return todo("Device::event_sync"); }
gwResult Device::event_wait(StreamId, gwEvent) { return todo("Device::event_wait"); }
gwResult Device::event_elapsed_ns(gwEvent, gwEvent, uint64_t*) { return todo("Device::event_elapsed_ns"); }
gwResult Device::sticky_error() const { return GW_OK; }
gwResult Device::reset_errors() { return todo("Device::reset_errors"); }
void Device::publish_fast_plan(jit::LaunchPlan*, const void*) {}
void Device::drop_fast_plans(const jit::Kernel*) {}
void Device::forget_kernel_plans(const jit::Kernel*) {}
bool api_permitted() { return !in_region(); }  // host functions and native operations will have to count too

}  // namespace gw::rt
