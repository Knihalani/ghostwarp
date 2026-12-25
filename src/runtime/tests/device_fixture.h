// device_fixture.h - kernels and an executor for tests of the device. The kernels are C++ functions: no compiler is involved.
#pragma once
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

#include "runtime/arena.h"
#include "runtime/device.h"
#include "runtime/ledger.h"
#include "runtime/tests/sanitizers.h"
#include "support/fake_plan.h"
#include "support/gw_test.h"

namespace gwt {

inline gw::KernelInfo info_with_params(const char* name, std::vector<gw::ParamInfo> params) {
  gw::KernelInfo k;
  k.name = name;
  for (uint32_t i = 0; i < params.size(); i++) {
    k.slots.push_back({gw::Slot::Param, params[i].kind, uint8_t(params[i].size), uint16_t(i), params[i].offset});
    k.param_bytes = params[i].offset + params[i].size;
  }
  k.params = std::move(params);
  return k;
}
constexpr gw::ParamInfo pointer_at(uint32_t offset) { return {offset, 8, 8, gw::ParamKind::Pointer}; }
constexpr gw::ParamInfo int_at(uint32_t offset) { return {offset, 4, 4, gw::ParamKind::Int}; }

// dst[i] = dst[i] * 3 + src[i] + add, one thread per element. Not commutative: launches in a wrong order give wrong numbers.
struct Mix {
  struct Params { uint32_t* dst; const uint32_t* src; uint32_t add; };
  explicit Mix(uint32_t blocks, uint32_t block = 16)
      : fake(info_with_params("mix", {pointer_at(0), pointer_at(8), int_at(16)}), {blocks, 1, 1}, {block, 1, 1}, code) {}
  static void code(const gw::GwLaunch* l, gw::WorkerCtx*, uint64_t b, uint64_t e) {
    const Params p = *static_cast<const Params*>(l->params);
    if (uintptr_t(p.dst) < 4096) write_to_wild_address(uintptr_t(p.dst));
    // An atomic store, because some tests watch the memory while kernels run. Two launches at the same time are still a data race.
    for (uint64_t i = b * l->threads_per_block; i < e * l->threads_per_block; i++) __atomic_store_n(&p.dst[i], p.dst[i] * 3 + p.src[i] + p.add, __ATOMIC_RELAXED);
  }
  gwResult launch(uint32_t* dst, const uint32_t* src, uint32_t add, gw::rt::StreamId s = 0) {
    void* args[] = {&dst, &src, &add};
    return gw::rt::Device::get().launch_args(&fake.plan, fake.plan.grid, args, s, 0, nullptr);
  }
  FakePlan fake;
};

// Runs in order like the plain one, but answers admit() and wants_more() as the test wants, and counts.
class TestExecutor final : public gw::rt::Executor {
 public:
  struct Control {
    std::atomic<bool> company{false}, writes_host{false}, more{false}, learns{false};
    std::atomic<double> est_ns{100};
    std::atomic<uint64_t> direct{0}, drained{0}, windows{0}, largest_window{0};
  };
  explicit TestExecutor(Control& c) : c_(c) {}
  void drain(gw::rt::OpLog& log, uint64_t until, uint32_t slot) override {
    EXPECT_EQ(slot, gw::rt::current_slot());
    EXPECT_FALSE(gw::rt::in_region());
    const uint64_t n = until - log.head();
    c_.drained += n;
    c_.windows++;
    if (n > c_.largest_window) c_.largest_window = n;
    plain_->drain(log, until, slot);
  }
  gw::rt::Fault run_now(const gw::rt::LaunchOp& op, uint32_t contract, uint32_t slot) override {
    c_.direct++;
    const gw::rt::Fault f = plain_->run_now(op, contract, slot);
    if (c_.learns) learn();
    return f;
  }
  gw::rt::Admission admit(const gw::rt::LaunchOp& op) override {
    gw::rt::AllocInfo a{};
    const bool pinned = gw::rt::arena_find(uintptr_t(static_cast<const Mix::Params*>(op.launch.params)->dst), &a) && (a.flags & GW_MEM_HOST);
    return {c_.est_ns, true, c_.writes_host || pinned, c_.company};
  }
  bool wants_more(gw::rt::OpLog&) override { return c_.more; }

 private:
  // Puts a fact about some memory into the ledger. It disappears with the next launch.
  void learn() {
    static const uint32_t kind = gw::rt::Ledger::new_kind("test.learnt");
    static char* const p = static_cast<char*>(gw::rt::arena_alloc(64));
    gw::rt::Ledger::get().put({kind, {uintptr_t(p), uintptr_t(p) + 64}, 0}, std::make_shared<int>(1), 4);
  }

  Control& c_;
  std::unique_ptr<gw::rt::Executor> plain_ = gw::rt::make_inorder_executor();
};

// Installs a TestExecutor for the duration of a test, and leaves the device idle and without errors.
struct WithExecutor {
  WithExecutor() { device.set_executor(std::make_unique<TestExecutor>(control)); }
  ~WithExecutor() {
    device.reset_errors();
    device.set_executor(gw::rt::make_inorder_executor());
  }
  TestExecutor::Control control;
  gw::rt::Device& device = gw::rt::Device::get();
};

// Device memory that is freed through the log.
struct DeviceArray {
  explicit DeviceArray(size_t count, uint32_t flags = 0) : n(count), p(static_cast<uint32_t*>(gw::rt::arena_alloc(count * 4, flags | GW_MEM_ZERO))) {}
  ~DeviceArray() { gw::rt::Device::get().free_async(p, 0); }
  DeviceArray(const DeviceArray&) = delete;
  size_t n;
  uint32_t* p;
};

}  // namespace gwt
