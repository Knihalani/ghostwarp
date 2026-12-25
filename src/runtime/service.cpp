// The service thread: see service_post in pool_internal.h.
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

class Service {
 public:
  void post(void (*fn)(void*), void* arg) {
    std::lock_guard lock(mu_);
    if (!started_) {
      std::thread([this] { run(); }).detach();
      started_ = true;
    }
    jobs_.push_back({fn, arg});
    ready_.notify_one();
  }

 private:
  struct Job { void (*fn)(void*); void* arg; };

  void run() {
    std::unique_lock lock(mu_);
    for (;;) {
      ready_.wait(lock, [&] { return !jobs_.empty(); });
      const Job j = jobs_.front();
      jobs_.pop_front();
      lock.unlock();
      j.fn(j.arg);
      lock.lock();
    }
  }

  std::mutex mu_;
  std::condition_variable ready_;
  std::deque<Job> jobs_;
  bool started_ = false;
};

}  // namespace

void service_post(void (*fn)(void*), void* arg) {
  static Service* const service = new Service;
  service->post(fn, arg);
}

}  // namespace gw::rt
