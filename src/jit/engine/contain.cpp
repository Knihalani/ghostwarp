#include "jit/engine/contain.h"

#include <llvm/Support/ErrorHandling.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include "runtime/pool.h"

namespace gw::jit {

double g_job_budget_s = 5.0;

namespace {

constexpr size_t kStackBytes = 256 << 20;    // address space only: LLVM recurses deeply on large functions
constexpr size_t kSignalStackBytes = 64 << 10;
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

// Where a crash on this thread continues. Null: not our business. Initial-exec, because a signal handler must not allocate thread-local storage.
__attribute__((tls_model("initial-exec"))) thread_local sigjmp_buf* t_escape = nullptr;
__attribute__((tls_model("initial-exec"))) thread_local int t_signal = 0;
thread_local char t_message[512];
thread_local Urgency t_urgency = Urgency::Launch;

struct sigaction g_previous[NSIG];
std::atomic<bool> g_exiting{false};

void on_signal(int sig, siginfo_t* info, void* context) {
  if (sigjmp_buf* escape = t_escape) {
    t_escape = nullptr;
    t_signal = sig;
    siglongjmp(*escape, 1);
  }
  const struct sigaction& next = g_previous[sig];
  if (next.sa_flags & SA_SIGINFO) return next.sa_sigaction(sig, info, context);
  if (next.sa_handler == SIG_IGN) return;
  if (next.sa_handler != SIG_DFL) return next.sa_handler(sig);
  // Default action: on return the instruction faults again, now for good. abort() and signals from outside have to be repeated.
  struct sigaction standard = {};
  standard.sa_handler = SIG_DFL;
  sigaction(sig, &standard, nullptr);
  if (sig == SIGABRT || info->si_code <= 0) raise(sig);
}

void on_llvm_error(void*, const char* reason, bool) {
  sigjmp_buf* escape = t_escape;
  if (!escape) return;  // LLVM ends the process
  t_escape = nullptr;
  t_signal = 0;
  std::snprintf(t_message, sizeof t_message, "LLVM: %s", reason);
  siglongjmp(*escape, 1);
}

void install_once() {
  static const bool done = [] {
    rt::num_slots();  // starts the pool, whose fault handler then comes after ours in the chain
    for (int sig : kSignals) {
      struct sigaction ours = {};
      ours.sa_sigaction = on_signal;
      ours.sa_flags = SA_SIGINFO | SA_ONSTACK;
      sigemptyset(&ours.sa_mask);
      sigaction(sig, &ours, &g_previous[sig]);
    }
    llvm::install_fatal_error_handler(on_llvm_error);
    // Registered after LLVM's own global objects exist, hence called before they are destroyed.
    std::atexit([] { g_exiting = true; });
    return true;
  }();
  (void)done;
}

// Calls fn(arg) so that a crash returns here. No object with a destructor may live in this frame.
__attribute__((noinline)) bool protect(void (*fn)(void*), void* arg) {
  sigjmp_buf here;
  sigjmp_buf* outer = t_escape;
  if (sigsetjmp(here, 1)) {
    t_escape = outer;
    return false;
  }
  t_escape = &here;
  fn(arg);
  t_escape = outer;
  return true;
}

std::string crash_text() {
  if (t_signal == 0) return t_message;
  return std::string("crashed with signal ") + strsignal(t_signal);
}

// Runs fn, translating exceptions and crashes to text. False if it did not complete.
bool protect_function(const std::function<void()>& fn, std::string* why) {
  struct Call { const std::function<void()>* fn; std::string* why; bool ok; } call{&fn, why, true};
  const bool returned = protect([](void* p) {
    auto* c = static_cast<Call*>(p);
    try {
      (*c->fn)();
    } catch (const std::exception& e) {
      *c->why = std::string("exception: ") + e.what();
      c->ok = false;
    } catch (...) {
      *c->why = "exception";
      c->ok = false;
    }
  }, &call);
  if (!returned) *why = crash_text();
  return returned && call.ok;
}

struct Worker {
  std::mutex m;
  std::condition_variable changed;
  std::function<void()>* job = nullptr;  // set by the caller, taken by the worker
  bool done = false, ok = false, abandoned = false;
  std::string why;
  Urgency urgency = Urgency::Launch;
  pthread_t thread{};
  pid_t tid = 0;
};

std::mutex g_idle_mutex;
std::vector<Worker*> g_idle;  // never destroyed: threads are still running when static objects go away

void sleep_forever() { for (;;) pause(); }

void* worker_main(void* arg) {
  auto* w = static_cast<Worker*>(arg);
  void* signal_stack = mmap(nullptr, kSignalStackBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (signal_stack != MAP_FAILED) {
    stack_t s = {};
    s.ss_sp = signal_stack;
    s.ss_size = kSignalStackBytes;
    sigaltstack(&s, nullptr);
  }
  set_current_urgency(w->urgency);
  std::unique_lock lock(w->m);
  w->tid = pid_t(syscall(SYS_gettid));
  for (;;) {
    w->changed.wait(lock, [&] { return w->job; });
    std::function<void()>* job = std::exchange(w->job, nullptr);
    lock.unlock();
    std::string why;
    const bool ok = protect_function(*job, &why);
    if (g_exiting) sleep_forever();  // crashes are to be expected while the process takes itself apart
    const bool crashed = !ok && !why.starts_with("exception");
    if (!crashed) delete job;  // after a crash its objects are in an unknown state
    lock.lock();
    w->done = true;
    w->ok = ok;
    w->why = std::move(why);
    if (w->abandoned) {
      lock.unlock();
      delete w;
      break;
    }
    w->changed.notify_all();
    if (crashed) break;  // LLVM may have left thread-local state behind: retire the thread. The caller deletes *w
  }
  if (signal_stack != MAP_FAILED) {
    stack_t off = {};
    off.ss_flags = SS_DISABLE;
    sigaltstack(&off, nullptr);
    munmap(signal_stack, kSignalStackBytes);
  }
  return nullptr;
}

Worker* take_worker(Urgency urgency) {
  {
    std::lock_guard lock(g_idle_mutex);
    auto at = std::find_if(g_idle.begin(), g_idle.end(), [&](Worker* w) { return w->urgency == urgency; });
    if (at != g_idle.end()) {
      Worker* w = *at;
      g_idle.erase(at);
      return w;
    }
  }
  auto* w = new Worker;
  w->urgency = urgency;
  pthread_attr_t attributes;
  pthread_attr_init(&attributes);
  pthread_attr_setstacksize(&attributes, kStackBytes);
  pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
  const int failed = pthread_create(&w->thread, &attributes, worker_main, w);
  pthread_attr_destroy(&attributes);
  if (failed) {
    delete w;
    return nullptr;
  }
  return w;
}

double cpu_seconds(const Worker& w) {
  clockid_t clock;
  timespec t;
  if (pthread_getcpuclockid(w.thread, &clock) || clock_gettime(clock, &t)) return 0;
  return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

}  // namespace

Urgency current_urgency() { return t_urgency; }
void set_current_urgency(Urgency u) {
  t_urgency = u;
  const pid_t self = pid_t(syscall(SYS_gettid));
  if (u == Urgency::Background) setpriority(PRIO_PROCESS, id_t(self), 10);
  if (u == Urgency::Speculative) {
    sched_param none = {};
    sched_setscheduler(self, SCHED_IDLE, &none);
  }
}

bool run_contained(std::function<void()> job, std::string* why) {
  install_once();
  Worker* w = take_worker(t_urgency);
  if (!w) {
    *why = "cannot start a thread";
    return false;
  }
  std::unique_lock lock(w->m);
  w->done = false;
  w->job = new std::function<void()>(std::move(job));
  w->changed.notify_all();

  // Wall time is no measure on a busy machine, so look at the clock of the thread once the budget may be used up.
  const double budget = g_job_budget_s, cpu_before = cpu_seconds(*w);
  const auto start = std::chrono::steady_clock::now();
  auto wait = std::chrono::duration<double>(budget);
  while (!w->changed.wait_for(lock, wait, [&] { return w->done; })) {
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), cpu = cpu_seconds(*w) - cpu_before;
    if (cpu >= budget || wall >= 10 * budget) {
      w->abandoned = true;  // from here on *w belongs to its thread
      sched_param none = {};
      sched_setscheduler(w->tid, SCHED_IDLE, &none);
      char text[80];
      std::snprintf(text, sizeof text, "no result after %.1f s (%.1f s of CPU time), abandoned", wall, cpu);
      *why = text;
      return false;
    }
    wait = std::chrono::duration<double>(std::max(0.01, std::min(budget - cpu, 0.1)));
  }
  const bool ok = w->ok, crashed = !ok && !w->why.starts_with("exception");
  *why = std::move(w->why);
  lock.unlock();
  if (crashed) {
    delete w;
  } else {
    std::lock_guard idle(g_idle_mutex);
    g_idle.push_back(w);
  }
  return ok;
}

bool run_guarded(const std::function<void()>& fn, std::string* why) {
  install_once();
  return protect_function(fn, why);
}

}  // namespace gw::jit
