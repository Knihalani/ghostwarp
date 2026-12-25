#include "jit/engine/background.h"

#include <thread>

#include "runtime/pool.h"

namespace gw::jit {

namespace {
thread_local const void* t_running_owner = nullptr;
thread_local bool t_is_compile_thread = false;
}  // namespace

void BackgroundQueue::submit(Urgency urgency, const void* owner, std::function<void()> job) {
  if (urgency == Urgency::Launch) urgency = Urgency::Background;
  std::lock_guard lock(m_);
  if (closed_) return;
  Lane& lane = lanes_[index(urgency)];
  lane.items.push_back({owner, std::move(job)});
  if (!lane.started) {
    lane.started = true;
    std::thread([this, &lane, urgency] { run(lane, urgency); }).detach();
  }
  if (urgency == Urgency::Background && lane.items.size() == 1 && !lane.busy) rt::set_background_threads(1);
  lane.wake.notify_one();
}

void BackgroundQueue::run(Lane& lane, Urgency urgency) {
  t_is_compile_thread = true;
  set_current_urgency(urgency);
  std::unique_lock lock(m_);
  for (;;) {
    if (lane.items.empty()) {
      if (lane.busy && urgency == Urgency::Background) rt::set_background_threads(0);
      lane.busy = false;
      changed_.notify_all();
      lane.wake.wait(lock, [&] { return !lane.items.empty(); });
    }
    Item item = std::move(lane.items.front());
    lane.items.pop_front();
    lane.busy = true;
    lane.running = t_running_owner = item.owner;
    lock.unlock();
    item.job();
    item.job = nullptr;  // what it holds dies outside the lock
    lock.lock();
    lane.running = t_running_owner = nullptr;
    changed_.notify_all();
  }
}

void BackgroundQueue::cancel(const void* owner) {
  std::deque<Item> dropped;  // destroyed after the lock is released
  std::unique_lock lock(m_);
  for (Lane& lane : lanes_) {
    for (auto i = lane.items.begin(); i != lane.items.end();) {
      if (i->owner != owner) { ++i; continue; }
      dropped.push_back(std::move(*i));
      i = lane.items.erase(i);
    }
  }
  if (!lanes_[0].busy && lanes_[0].items.empty() && !dropped.empty()) rt::set_background_threads(0);
  changed_.notify_all();
  if (t_running_owner == owner) return;
  changed_.wait(lock, [&] { return lanes_[0].running != owner && lanes_[1].running != owner; });
}

void BackgroundQueue::close(std::chrono::milliseconds patience) {
  if (t_is_compile_thread) return;
  std::deque<Item> dropped[2];  // destroyed after the lock is released
  std::unique_lock lock(m_);
  closed_ = true;
  changed_.wait_for(lock, patience, [&] { return lanes_[0].items.empty() && !lanes_[0].busy && lanes_[1].items.empty() && !lanes_[1].busy; });
  for (int i = 0; i < 2; i++) dropped[i].swap(lanes_[i].items);
  changed_.wait(lock, [&] { return !lanes_[0].busy && !lanes_[1].busy; });
}

void BackgroundQueue::wait_idle() {
  if (t_is_compile_thread) return;
  std::unique_lock lock(m_);
  changed_.wait(lock, [&] { return lanes_[0].items.empty() && !lanes_[0].busy && lanes_[1].items.empty() && !lanes_[1].busy; });
}

}  // namespace gw::jit
