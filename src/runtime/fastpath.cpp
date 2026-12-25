// Stub: the fast path never matches, so every launch and sync takes the slow path. Prototype: scratchpad moonshot-launch-100ns/src/runtime.cpp.
#include <array>

#include "ghostwarp/fastpath.h"
#include "runtime/device.h"

namespace {

// Empty cache slots and the idle recorder point at entries whose key is no address of a host stub.
const void* const kNoStub = reinterpret_cast<const void*>(~uintptr_t(0));
const gwFastPlan g_no_plan = {kNoStub, 0, 0, 0, 0, [](void* const*, const gwFastPlan*) { return 0; }, 0, 0};
constexpr auto kNoPlans = [] {
  std::array<const gwFastPlan*, 256> a{};
  for (auto& p : a) p = &g_no_plan;
  return a;
}();
gwExpect g_never = {{}, {}, kNoStub, 0, 0, 0, 0, nullptr, &g_never, 0};

}  // namespace

extern "C" {
__thread gwTls gw_tls __attribute__((tls_model("initial-exec"))) = {&g_never, 0, 0, 0, kNoPlans.data(), 0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr};
int gw_multi = 0;
int gw_recording = 0;
gwResult gwSyncSlow(void) { return gw::rt::Device::get().sync_all(); }
}
