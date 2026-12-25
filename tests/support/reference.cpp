#include "support/reference.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "base/types.h"

namespace gwt {
namespace {

// A barrier over the threads that are still alive, with the three reductions of bar.red.
class BlockBarrier {
 public:
  explicit BlockBarrier(uint32_t threads) : alive_(threads) {}
  struct Votes { uint32_t yes, all; };
  Votes wait(bool vote) {
    std::unique_lock lock(mu_);
    yes_ += vote;
    const uint64_t round = round_;
    if (++waiting_ == alive_) release();
    else cv_.wait(lock, [&] { return round_ != round; });
    return last_;
  }
  void leave() {
    std::lock_guard lock(mu_);
    if (waiting_ == --alive_ && alive_) release();
  }

 private:
  void release() {
    last_ = {yes_, waiting_};
    yes_ = waiting_ = 0;
    round_++;
    cv_.notify_all();
  }
  std::mutex mu_;
  std::condition_variable cv_;
  uint32_t alive_, waiting_ = 0, yes_ = 0;
  uint64_t round_ = 0;
  Votes last_{};
};

struct Thread { const gw::GwLaunch* launch; gw::Dim3 tid, ctaid; BlockBarrier* barrier; };
thread_local Thread t;

template <int Axis> uint32_t tid() { return t.tid[Axis]; }
template <int Axis> uint32_t ntid() { return t.launch->block[Axis]; }
template <int Axis> uint32_t ctaid() { return t.ctaid[Axis]; }
template <int Axis> uint32_t nctaid() { return t.launch->grid[Axis]; }
uint32_t dynshared() { return t.launch->dynamic_shared; }
uint64_t sharedsize() { return t.launch->shared_bytes; }
void barrier(char*) { t.barrier->wait(false); }
uint32_t barrier_popc(bool p, char*) { return t.barrier->wait(p).yes; }
bool barrier_and(bool p, char*) { const auto v = t.barrier->wait(p); return v.yes == v.all; }
bool barrier_or(bool p, char*) { return t.barrier->wait(p).yes != 0; }

template <class F> const void* address(F* f) { return reinterpret_cast<const void*>(f); }
gw::Dim3 position(uint64_t linear, const uint32_t extent[3]) {
  return {uint32_t(linear % extent[0]), uint32_t(linear / extent[0] % extent[1]), uint32_t(linear / extent[0] / extent[1])};
}

}  // namespace

void run_reference(std::string_view ir, const gw::KernelInfo& info, const gw::GwLaunch& launch, std::span<const Symbol> symbols) {
  auto ctx = std::make_unique<llvm::LLVMContext>();
  auto module = parse_ir(ir, *ctx);
  MiniJit jit;
  for (const Symbol& s : symbols) jit.define(s.name, s.address);
  const Symbol position_functions[] = {
    {"gw.tid.x", address(tid<0>)}, {"gw.tid.y", address(tid<1>)}, {"gw.tid.z", address(tid<2>)},
    {"gw.ntid.x", address(ntid<0>)}, {"gw.ntid.y", address(ntid<1>)}, {"gw.ntid.z", address(ntid<2>)},
    {"gw.ctaid.x", address(ctaid<0>)}, {"gw.ctaid.y", address(ctaid<1>)}, {"gw.ctaid.z", address(ctaid<2>)},
    {"gw.nctaid.x", address(nctaid<0>)}, {"gw.nctaid.y", address(nctaid<1>)}, {"gw.nctaid.z", address(nctaid<2>)},
    {"gw.dynshared", address(dynshared)}, {"gw.sharedsize", address(sharedsize)},
    {"gw.barrier", address(barrier)}, {"gw.barrier.popc", address(barrier_popc)}, {"gw.barrier.and", address(barrier_and)}, {"gw.barrier.or", address(barrier_or)},
  };
  for (const Symbol& s : position_functions) jit.define(s.name, s.address);
  jit.add(std::move(module), std::move(ctx));
  const auto kernel = jit.fn<void (*)(const void*, char*)>(info.name.c_str());

  std::vector<uint64_t> shared(launch.shared_bytes / 8 + 1);
  for (uint64_t b = 0; b < launch.nblocks; b++) {
    BlockBarrier block_barrier(launch.threads_per_block);
    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < launch.threads_per_block; i++) {
      threads.emplace_back([&, b, i] {
        t = {&launch, position(i, launch.block), position(b, launch.grid), &block_barrier};
        kernel(launch.params, reinterpret_cast<char*>(shared.data()));
        block_barrier.leave();
      });
    }
    for (auto& x : threads) x.join();
  }
}

}  // namespace gwt
