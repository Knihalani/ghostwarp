// contain.h - run code that may crash, hang or give up through report_fatal_error, and survive it. Private to module jit.
//
// All work with LLVM runs on helper threads with a large stack. A signal or an LLVM fatal error on such a thread ends the job, not the process; a job over its
// budget is abandoned: the caller goes on, the thread keeps running at the lowest priority until the job ends by itself. Either way whatever the job had
// allocated is lost. That is the price, paid only when something is badly wrong.
#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/status.h"

namespace gw::jit {

// Who waits for the job. Each kind has threads of its own, because an unprivileged thread cannot raise its priority again.
enum class Urgency : uint8_t {
  Launch,       // a host thread: normal priority
  Background,   // launches that will use the code soon: SCHED_OTHER, nice 10
  Speculative,  // nobody: SCHED_IDLE
};
// The urgency of the calling helper or queue thread, Launch on any other thread.
Urgency current_urgency();
void set_current_urgency(Urgency u);  // also sets the priority of the calling thread; cannot be undone

// CPU time that one job may use, in seconds. 5 in production; tests of the watchdog shorten it. A job that uses no CPU time (a deadlock) is given up after ten
// times as long.
extern double g_job_budget_s;

// Runs the job on a helper thread and waits for it. False: it crashed, was abandoned or threw, *why says which. The job must own everything it uses, because an
// abandoned one runs on.
bool run_contained(std::function<void()> job, std::string* why);

template <class T> Expected<T> contained(const std::string& what, std::function<Expected<T>()> job) {
  auto result = std::make_shared<std::optional<Expected<T>>>();
  std::string why;
  if (!run_contained([result, job = std::move(job)] { result->emplace(job()); }, &why)) return Error{GW_ERROR_COMPILE, what + ": " + why};
  return std::move(**result);
}

// The same protection against crashes, but on the calling thread and without a time limit: for callbacks of other modules that refer to their caller's stack.
// Destructors between the crash and here do not run.
bool run_guarded(const std::function<void()>& fn, std::string* why);

}  // namespace gw::jit
