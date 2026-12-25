// test_programs.h - kernels written in C++, a log made of a vector, and programs to run through the planner. No JIT and no analysis involved.
#pragma once
#include <cstring>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

#include "planner/planner.h"
#include "planner/window.h"
#include "runtime/arena.h"
#include "support/fake_plan.h"
#include "support/gw_test.h"

namespace gwpt {

using namespace gw;

// Every test kernel has the same parameters. Threads form a grid of nx x ny cells; arrays are nx cells wide.
struct Args {
  float *a = nullptr, *b = nullptr, *c = nullptr;
  float s = 0;
  int32_t nx = 0, ny = 1;
};
enum SlotIndex : int { kA, kB, kC, kS, kNx, kNy };

// What one thread does.
using ThreadFn = void (*)(const Args&, int64_t x, int64_t y);

// One access of the thread (x, y): array[(y + dy) * nx + x + dx].
struct CellAccess { int slot; analysis::Mode mode; int dx = 0, dy = 0; };
struct KernelText {
  const char* name;
  ThreadFn thread;
  std::vector<CellAccess> accesses;
  int rim = 0;                       // threads closer than this to the edge of the grid do nothing
  bool known = true;                 // false: the footprint is reported as unknown
};

const KernelText& scale();           // b = s * a
const KernelText& axpy();            // b = s * a + b
const KernelText& add();             // c = a + b
const KernelText& increment();       // b = b + s
const KernelText& jacobi();          // b = mean of the four neighbours of a, inside
const KernelText& blur_x();          // b = (a[x-1] + a[x] + a[x+1]) / 3, inside
const KernelText& mystery();         // like scale, but nobody knows what it touches

// A plan for one kernel and shape. Threads are run by plain loops, with a Blocks and a Box entry.
class TestPlan {
 public:
  TestPlan(const KernelText& text, uint32_t nx, uint32_t ny, uint32_t block = 32);
  ~TestPlan();                       // like the end of a kernel: the planner forgets what it learned
  jit::LaunchPlan* plan() { return &fake_->plan; }
  const KernelText& text() const { return text_; }
  GwLaunch record(const void* params) const;
  // Runs the whole launch on the calling thread, without the engine.
  void run_reference(const Args& args) const;
  uint32_t nx, ny;

 private:
  const KernelText& text_;
  std::unique_ptr<gwt::FakePlan> fake_;
};

// Installs footprints for TestPlans; removes them when it goes out of scope.
struct TestFootprints { TestFootprints(); ~TestFootprints(); };

// A log over vectors. Submission never blocks and nothing runs before drain() is called.
class TestLog final : public rt::OpLog {
 public:
  uint64_t head() const override { return head_; }
  uint64_t tail() const override { return ops_.size(); }
  rt::Op& at(uint64_t seq) override { return *ops_[seq]; }
  void retire_to(uint64_t seq, uint64_t fault) override;
  bool failed() const override { return fault_ != 0; }
  void run_host_fn() override;

  void launch(TestPlan& plan, const Args& args, uint32_t contract = 0);
  void launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, size_t bytes);  // of a real kernel
  void loop(std::vector<std::pair<TestPlan*, Args>> body, std::vector<Args> second, uint64_t iters, uint64_t reps = 1);
  void copy(void* dst, const void* src, size_t bytes, bool staged = false);
  void set(void* dst, uint32_t value, size_t words);
  void free(void* p);
  void native(gwNativeFn fn, std::vector<gwSpan> spans);
  void host_fn(void (*fn)(void*), void* user);
  void event(bool timing);

  std::vector<uint64_t> retired;     // every value retire_to was called with
  uint64_t fault() const { return fault_; }

 private:
  rt::Op& push(rt::OpKind kind);
  struct alignas(64) Block { char bytes[256]; };
  std::vector<std::unique_ptr<rt::Op>> ops_;
  std::deque<Block> params_;
  std::deque<std::vector<char>> staging_;
  std::deque<rt::LaunchLoop> loops_;
  std::deque<std::vector<gwSpan>> spans_;
  uint64_t head_ = 0, fault_ = 0;
};

// Drains everything in the log through a fresh planner.
void run(TestLog& log);

}  // namespace gwpt
