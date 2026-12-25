// thread_state.h - what the runtime knows about the calling thread, and how code that may fault is abandoned. Private to src/runtime.
#pragma once
#include <setjmp.h>

#include <cstdint>

#include "runtime/pool.h"

namespace gw::rt {

struct Landing { jmp_buf where; };
struct HostThread;

// One per thread, in static TLS so that every access is a single instruction, also inside libghostwarp.so. Keep it small: the static TLS that glibc sets
// aside for libraries loaded with dlopen() is about 1.6 KB for all of them together.
struct ThreadState {
  uint32_t slot;          // pool threads: their number. Host threads: 0
  uint32_t tag;           // identity for locks. Pool threads: the slot number; others: a unique number >= kMaxSlots; 0 = not assigned yet
  uint32_t region_depth;  // > 0 while a region function runs
  uint32_t lead_depth;    // how often this thread holds rt::Lead
  uint32_t engine_code;   // > 0 while a host function or a native operation runs
  uint32_t tile_config;   // AMX configuration that is loaded, 0 = none
  Landing* landing;       // where a fault continues; null while no region function runs
  Fault caught;           // set by abandon()
  HostThread* host;       // see fast_paths.h; null until the thread submits something
  bool prepared;          // the thread has an alternate signal stack
  bool ended;             // its thread-local objects are gone
};
static_assert(sizeof(ThreadState) <= 64);
extern constinit thread_local ThreadState t_thread __attribute__((tls_model("initial-exec")));

inline bool is_pool_thread() { return t_thread.slot != 0; }
uint32_t thread_tag();  // assigns one on first use

// Ends the region function that runs on this thread and reports `f`. Destructors do not run.
[[noreturn]] void abandon(Fault f);

// Signal handlers for SIGSEGV, SIGBUS, SIGFPE and SIGILL, once per process, chained to those that were there before.
void install_fault_handlers();
// Gives the thread a signal stack if it has none, so that a stack overflow of guest code can be handled.
void prepare_thread_for_faults();

// Text for the last trap or assertion, for the sticky error. Set by the thread that traps, read after the region has ended.
void set_trap_text(const char* text);
void take_trap_text(char* out, size_t n);  // empty if there is none

}  // namespace gw::rt
