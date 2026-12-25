// fastpath_internal.h - the runtime's side of ghostwarp/fastpath.h. Private to src/runtime.
#pragma once
#include <cstdint>

#include "ghostwarp/fastpath.h"

namespace gw::rt {

// An expectation that no launch matches, a plan that no launch finds, and a cache full of those.
extern gwExpect g_expect_nothing;
extern const gwFastPlan g_no_plan;
const gwFastPlan* const* no_plans();

// Keeps the calling thread out of both fast modes while it runs code that must not launch: region functions, native operations, host functions.
class FastPathPause {
 public:
  FastPathPause() : cur_(gw_tls.cur) {
    gw_tls.imm_left = 0;
    gw_tls.cur = &g_expect_nothing;
  }
  ~FastPathPause() { gw_tls.cur = cur_; }
  FastPathPause(const FastPathPause&) = delete;
  FastPathPause& operator=(const FastPathPause&) = delete;

 private:
  gwExpect* cur_;
};

// Prints which kernel an immediate launch was running when it hit a fault, for the signal handler. The process then dies.
void explain_immediate_fault(int signal, const void* address, uintptr_t pc);

}  // namespace gw::rt
