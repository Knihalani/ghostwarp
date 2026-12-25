// Runtime calls made by generated code. The clocks are complete, the rest are stubs.
#include <sched.h>

#include <cstdio>
#include <cstdlib>

#include "base/abi.h"
#include "base/cpu.h"

namespace gw {
extern "C" {
void gw_rt_trap(const GwLaunch*, WorkerCtx*, uint32_t code, uint64_t thread) { std::fprintf(stderr, "ghostwarp: trap %u in thread %llu\n", code, (unsigned long long)thread); std::abort(); }
void gw_rt_assert(const char* message, const char* file, uint32_t line, const char* function) { std::fprintf(stderr, "%s:%u: %s: Assertion `%s` failed.\n", file, line, function, message); std::abort(); }
void gw_rt_spin(const GwLaunch*, WorkerCtx*) { sched_yield(); }
int gw_rt_vprintf(const char*, const void*) { return -1; }
void* gw_rt_malloc(size_t) { return nullptr; }
void gw_rt_free(void*) {}
uint64_t gw_rt_clock64() { return tsc(); }
uint64_t gw_rt_globaltimer() { return now_ns(); }
}
}  // namespace gw
