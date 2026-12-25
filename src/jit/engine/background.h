// background.h - the compile threads. Private to module jit.
#pragma once
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>

#include "jit/engine/contain.h"

namespace gw::jit {

// Two queues with one thread each: code that launches will use (nice 10; while there is such work the pool is asked to leave a CPU free), and alternatives that
// may never be used (SCHED_IDLE). A thread starts with its first job and lives for ever.
class BackgroundQueue {
 public:
  // owner: for cancel(). Jobs may submit further jobs.
  void submit(Urgency urgency, const void* owner, std::function<void()> job);
  // Drops the waiting jobs of this owner and waits until none of them runs, unless called from that job.
  void cancel(const void* owner);
  // Until both queues are empty. Returns at once on a compile thread.
  void wait_idle();
  // For the end of the process: waits for so long at most, drops what is still waiting and everything that comes later, and waits for the jobs that run.
  void close(std::chrono::milliseconds patience);

 private:
  struct Item { const void* owner; std::function<void()> job; };
  struct Lane { std::deque<Item> items; const void* running = nullptr; bool busy = false, started = false; std::condition_variable wake; };
  static size_t index(Urgency u) { return u == Urgency::Speculative; }
  void run(Lane& lane, Urgency urgency);

  std::mutex m_;
  std::condition_variable changed_;
  Lane lanes_[2];
  bool closed_ = false;
};

}  // namespace gw::jit
