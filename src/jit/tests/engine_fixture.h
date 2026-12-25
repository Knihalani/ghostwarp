// engine_fixture.h - an engine with fake back ends for the tests of module jit.
#pragma once
#include <unistd.h>

#include <filesystem>

#include "base/env.h"
#include "fakes.h"
#include "jit/engine/contain.h"
#include "runtime/pool.h"
#include "support/gw_test.h"
#include "support/samples.h"

namespace gwt {
using namespace gw;
using jit::BackendId;

// Two loop back ends in place of the real wfv and scalar ones, nothing else, no tuning, no disk cache.
class EngineTest : public ::testing::Test {
 protected:
  void SetUp() override {
    saved_ = config();
    config_for_tests().tune = false;
    config_for_tests().log = 0;
    static jit::EngineState& e = jit::engine();
    for (auto& b : e.backends) b.store(nullptr);
    jit::Engine::get().register_backend(jit::make_interp_backend());
    wfv = add(BackendId::Wfv);
    scalar = add(BackendId::Scalar);
    scalar->proposals[0].cost = 50;
    budget_ = jit::g_job_budget_s;
    before_ = jit::Engine::get().counters();
  }
  void TearDown() override {
    jit::Engine::get().wait_idle();
    config_for_tests() = saved_;
    jit::g_job_budget_s = budget_;
    jit::engine().disk = jit::DiskCache("off");
  }
  LoopBackend* add(BackendId id) {
    auto b = std::make_unique<LoopBackend>(id);
    LoopBackend* p = b.get();
    jit::Engine::get().register_backend(std::move(b));
    return p;
  }
  uint64_t compiles() const { return jit::Engine::get().counters().compiles - before_.compiles; }
  uint64_t disk_hits() const { return jit::Engine::get().counters().disk_hits - before_.disk_hits; }
  uint64_t fallbacks() const { return jit::Engine::get().counters().fallbacks - before_.fallbacks; }

  static std::shared_ptr<jit::Program> saxpy_program() { return IrProgram().kernel(kSaxpyIR, saxpy_info()).load(); }
  // One launch through the engine, checked.
  static const jit::Variant* run_saxpy(jit::Kernel& k, uint32_t grid = 5, uint32_t block = 32) {
    Saxpy s(grid, block);
    auto p = k.plan({grid, 1, 1}, {block, 1, 1}, 0, 0);
    if (!p.ok()) { ADD_FAILURE() << p.error().detail; return nullptr; }
    s.launch.plan = *p;
    auto c = jit::Tuner::get().choose(**p, s.launch, nullptr);
    if (!c.ok()) { ADD_FAILURE() << c.error().detail; return nullptr; }
    c->v[0]->blocks(&s.launch, &rt::worker_ctx(0), 0, grid);
    s.expect_done();
    return c->v[0];
  }

  LoopBackend *wfv = nullptr, *scalar = nullptr;

 private:
  Config saved_;
  double budget_ = 0;
  jit::Engine::Counters before_{};
};

struct TemporaryDirectory {
  TemporaryDirectory() : path(std::filesystem::temp_directory_path() / ("gw_jit_test_" + std::to_string(getpid()))) { std::filesystem::remove_all(path); }
  ~TemporaryDirectory() { std::filesystem::remove_all(path); }
  std::filesystem::path path;
};

// x[i] *= n for all threads i.
inline const std::string_view kScaleIR = R"(
define void @scale(ptr noalias readonly %params, ptr noalias %shared) {
  %x = load i64, ptr %params, align 8
  %pn = getelementptr i8, ptr %params, i64 8
  %n = load i32, ptr %pn, align 4
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %t
  %i64 = sext i32 %i to i64
  %off = shl i64 %i64, 2
  %a = add i64 %x, %off
  %p = inttoptr i64 %a to ptr
  %v = load i32, ptr %p, align 4
  %s = mul i32 %v, %n
  store i32 %s, ptr %p, align 4
  ret void
}
declare i32 @gw.ctaid.x()
declare i32 @gw.ntid.x()
declare i32 @gw.tid.x()
)";
inline KernelInfo scale_info() {
  KernelInfo k;
  k.name = "scale";
  k.params = {{0, 8, 8, ParamKind::Pointer}, {8, 4, 4, ParamKind::Int}};
  k.param_bytes = 12;
  return k;
}

}  // namespace gwt
