// Containment of faults in guest code: signal handlers and the way back to the region that called it.
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "ghostwarp/fastpath.h"
#include "runtime/fastpath_internal.h"
#include "runtime/pool_internal.h"
#include "runtime/thread_state.h"

namespace gw::rt {

constinit thread_local ThreadState t_thread __attribute__((tls_model("initial-exec"))) = {};

uint32_t thread_tag() {
  static std::atomic<uint32_t> next{kMaxSlots};
  if (!t_thread.tag) t_thread.tag = next.fetch_add(1, std::memory_order_relaxed);
  return t_thread.tag;
}

void abandon(Fault f) {
  ThreadState& t = t_thread;
  Landing* l = t.landing;
  if (!l) {
    std::fprintf(stderr, "ghostwarp: a trap was raised outside of any region\n");
    std::abort();
  }
  t.landing = nullptr;
  t.caught = f;
  longjmp(l->where, 1);              // the same as _longjmp after _setjmp, but thread sanitizer knows only this one
}

namespace {

constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};
struct sigaction g_previous[NSIG];

// The stack pointer is close to the faulting address: the guard page below the stack was hit, which means runaway recursion.
bool is_stack_overflow(const siginfo_t* info, void* context) {
#ifdef __x86_64__
  const auto sp = uintptr_t(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RSP]);
  const auto address = uintptr_t(info->si_addr);
  return address - (sp - (1u << 20)) < (2u << 20);
#else
  return false;
#endif
}

Fault describe(int sig, const siginfo_t* info, void* context) {
  if (sig == SIGFPE || sig == SIGILL) {
    set_trap_text(sig == SIGFPE ? "arithmetic exception" : "illegal instruction");
    return fault_trap(GW_ERROR_LAUNCH_FAILURE);
  }
  if (is_stack_overflow(info, context)) {
    set_trap_text("stack overflow, probably unbounded recursion");
    return fault_trap(GW_ERROR_LAUNCH_FAILURE);
  }
  return fault_at(uintptr_t(info->si_addr));
}

void on_signal(int sig, siginfo_t* info, void* context) {
  if (t_thread.landing) {
    // The handler does not return to the kernel. That is allowed: leaving by longjmp needs nothing but the registers saved by _setjmp, and the signal mask, which
    // is restored here. (SA_NODEFER is not enough. A library that wraps sigaction may block signals on its own; thread sanitizer blocks all of them.) The kernel has
    // reset MXCSR and the tile configuration for the handler; the landing site restores what it needs.
    const Fault f = describe(sig, info, context);
    pthread_sigmask(SIG_SETMASK, &static_cast<ucontext_t*>(context)->uc_sigmask, nullptr);
    abandon(f);
  }
  if (gw_tls.busy) explain_immediate_fault(sig, info->si_addr, uintptr_t(static_cast<ucontext_t*>(context)->uc_mcontext.gregs[REG_RIP]));
  const struct sigaction& old = g_previous[sig];
  if (old.sa_flags & SA_SIGINFO) return old.sa_sigaction(sig, info, context);
  if (old.sa_handler != SIG_DFL && old.sa_handler != SIG_IGN) return old.sa_handler(sig);
  signal(sig, SIG_DFL);  // the instruction runs again and ends the process with the right signal
  if (info->si_code <= 0) raise(sig);
}

// Frees the signal stack when its thread ends.
struct SignalStack {
  void* memory = nullptr;
  static constexpr size_t kBytes = 128 << 10;  // the frame of a thread with AMX state alone takes 12 KB
  ~SignalStack() {
    if (!memory) return;
    stack_t off{};
    off.ss_flags = SS_DISABLE;
    sigaltstack(&off, nullptr);
    munmap(memory, kBytes);
  }
};
thread_local SignalStack t_signal_stack;

std::mutex g_text_mutex;
char g_text[256];

}  // namespace

void install_fault_handlers() {
  static std::once_flag once;
  std::call_once(once, [] {
    struct sigaction s{};
    s.sa_sigaction = on_signal;
    s.sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK;
    sigemptyset(&s.sa_mask);
    for (int sig : kSignals) sigaction(sig, &s, &g_previous[sig]);
  });
}

void prepare_thread_for_faults() {
  t_thread.prepared = true;
  stack_t present;
  if (sigaltstack(nullptr, &present) != 0 || !(present.ss_flags & SS_DISABLE)) return;
  void* p = mmap(nullptr, SignalStack::kBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (p == MAP_FAILED) return;
  stack_t mine{};
  mine.ss_sp = p;
  mine.ss_size = SignalStack::kBytes;
  if (sigaltstack(&mine, nullptr) == 0) t_signal_stack.memory = p;
  else munmap(p, SignalStack::kBytes);
}

// Called from the signal handler of a thread that was running guest code, so the mutex is never held by the same thread.
void set_trap_text(const char* text) {
  if (Pool::get().failure()) return;  // the region has failed already, and the first fault counts
  std::lock_guard lock(g_text_mutex);
  std::snprintf(g_text, sizeof g_text, "%s", text);
}
void take_trap_text(char* out, size_t n) {
  std::lock_guard lock(g_text_mutex);
  std::snprintf(out, n, "%s", g_text);
  g_text[0] = 0;
}

}  // namespace gw::rt
