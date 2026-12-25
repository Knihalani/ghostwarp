// The runtime's side of the launch fast path: the thread-local block that compiled stubs look at, and the caches of published plans.
#include "ghostwarp/fastpath.h"

#include <array>
#include <cstdio>

#include "runtime/device.h"
#include "runtime/fastpath_internal.h"

namespace gw::rt {
namespace {

// Empty cache slots and idle recorders point at entries whose key is not the address of any host stub.
const void* const kNoStub = reinterpret_cast<const void*>(~uintptr_t(0));
constexpr auto kNoPlans = [] {
  std::array<const gwFastPlan*, 256> a{};
  for (auto& p : a) p = &g_no_plan;
  return a;
}();

}  // namespace

const gwFastPlan g_no_plan = {kNoStub, 0, 0, 0, 0, [](void* const*, const gwFastPlan*) { return 0; }, 0, 0};
const gwFastPlan* const* no_plans() { return kNoPlans.data(); }
gwExpect g_expect_nothing = {{}, {}, kNoStub, 0, 0, 0, 0, nullptr, &g_expect_nothing, 0};

// The inline entry leaves no trace of itself, so look for the published plan whose code contains the instruction that faulted.
void explain_immediate_fault(int signal, const void* address, uintptr_t pc) {
  const jit::LaunchPlan* culprit = nullptr;
  uintptr_t begin = 0;
  for (int i = 0; i < 256; i++) {
    const gwFastPlan* p = gw_tls.cache[i];
    const auto entry = uintptr_t(p->entry);
    if (p == &g_no_plan || entry > pc || entry < begin) continue;
    culprit = reinterpret_cast<const jit::LaunchPlan*>(p);
    begin = entry;
  }
  std::fprintf(stderr, "ghostwarp: signal %d at address %p in an immediate launch", signal, address);
  if (culprit) {
    std::fprintf(stderr, ", probably of kernel %s with grid %u %u %u and block %u %u %u", culprit->info->name.c_str(), culprit->grid.x, culprit->grid.y,
                 culprit->grid.z, culprit->block.x, culprit->block.y, culprit->block.z);
  }
  std::fprintf(stderr, ". GW_CHECK=1 turns this into an error that the program can handle.\n");
}

}  // namespace gw::rt

extern "C" {
__thread gwTls gw_tls __attribute__((tls_model("initial-exec"))) = {
    &gw::rt::g_expect_nothing, 0, 0, 0, gw::rt::kNoPlans.data(), 0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr};
int gw_multi = 0;
int gw_recording = 0;
gwResult gwSyncSlow(void) {
  if (!gw::rt::api_permitted()) {
    gw::set_error_detail("a device sync in a parallel region, a host function or a native operation");
    return GW_ERROR_NOT_PERMITTED;
  }
  return gw::rt::Device::get().sync_all();
}
}
