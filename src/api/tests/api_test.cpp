// The parts of the C API that need no kernel. Launches of compiled kernels are covered by the contract test and by tests/oracle.
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "ghostwarp/fastpath.h"
#include "ghostwarp/ghostwarp.h"
#include "runtime/device.h"
#include "support/gw_test.h"

namespace {

std::string detail() {
  char text[256];
  gwGetLastErrorDetail(text, sizeof text);
  return text;
}
template <class T> T* alloc(size_t n, uint32_t flags = 0) {
  void* p = nullptr;
  EXPECT_EQ(gwMemAlloc(&p, n * sizeof(T), flags), GW_OK) << detail();
  return static_cast<T*>(p);
}

struct Api : ::testing::Test {
  // The API installs the planner. As long as that is a skeleton, which refuses every operation, the operations are run in order by the runtime itself.
  static void SetUpTestSuite() {
    void* p = nullptr;
    ASSERT_EQ(gwMemAlloc(&p, 64, 0), GW_OK);
    if (gwMemset(p, 0, 1, 64, nullptr) == GW_ERROR_NOT_IMPLEMENTED || gwDeviceSync() == GW_ERROR_NOT_IMPLEMENTED) {
      gwResetErrors();
      gw::rt::Device::get().set_executor(gw::rt::make_inorder_executor());
    }
    gwMemFree(p);
    ASSERT_EQ(gwDeviceSync(), GW_OK) << detail();
  }
};

TEST_F(Api, MemoryRoundTrip) {
  std::vector<int> in(1000), out(1000);
  std::iota(in.begin(), in.end(), 7);
  int* p = alloc<int>(1000);
  int* q = alloc<int>(1000, GW_MEM_MANAGED);
  EXPECT_EQ(gwMemcpy(p, in.data(), 4000, nullptr), GW_OK);
  EXPECT_EQ(gwMemcpy(q, p, 4000, nullptr), GW_OK);
  EXPECT_EQ(gwMemset(q + 10, 0xffffffff, 4, 5, nullptr), GW_OK);
  EXPECT_EQ(gwMemcpy(out.data(), q, 4000, GW_STREAM_BLOCKING), GW_OK);
  for (int i = 0; i < 1000; i++) ASSERT_EQ(out[size_t(i)], i >= 10 && i < 15 ? -1 : i + 7);
  EXPECT_EQ(gwMemcpy2D(p, 40, in.data(), 80, 40, 10, nullptr), GW_OK);
  EXPECT_EQ(gwHostAccess(p, 400, GW_READ), GW_OK);
  EXPECT_EQ(p[10], in[20]);
  EXPECT_EQ(gwMemFree(p), GW_OK);
  EXPECT_EQ(gwMemFree(p), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemFreeAsync(q, nullptr), GW_OK);
  EXPECT_EQ(gwMemFree(nullptr), GW_OK);
}

TEST_F(Api, ArgumentsAreChecked) {
  int* p = alloc<int>(10);
  void* v;
  EXPECT_EQ(gwMemAlloc(nullptr, 1, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemAlloc(&v, 1, 1 << 20), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemAlloc(&v, 0, 0), GW_OK);
  EXPECT_EQ(v, nullptr);
  EXPECT_EQ(gwMemAlloc(&v, ~size_t(0) / 2, 0), GW_ERROR_OUT_OF_MEMORY);
  EXPECT_EQ(gwMemset(p, 0, 3, 1, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemset(reinterpret_cast<char*>(p) + 1, 0, 4, 1, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemcpy(nullptr, p, 4, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemcpy(nullptr, nullptr, 0, nullptr), GW_OK);
  EXPECT_EQ(gwMemcpy(p, p + 1, 16, nullptr), GW_ERROR_INVALID_VALUE) << "overlap";
  EXPECT_EQ(gwHostAccess(p, 4, 0), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwLaunch(nullptr, {1, 1, 1}, {1, 1, 1}, 0, nullptr, 0, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_NE(detail(), "");
  EXPECT_EQ(gwLaunchNative(nullptr, nullptr, 0, nullptr, 0, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwPeekError(), GW_OK) << "none of these reached the device";
  gwMemFree(p);
}

TEST_F(Api, MemoryThatIsStillBeingFreedIsWaitedFor) {
  uint64_t free_bytes, total;
  ASSERT_EQ(gwMemGetInfo(&free_bytes, &total), GW_OK);
  const size_t big = total / 5 * 3;
  void *p, *q;
  ASSERT_EQ(gwMemAlloc(&p, big, 0), GW_OK);
  EXPECT_EQ(gwMemAlloc(&q, big, 0), GW_ERROR_OUT_OF_MEMORY);
  static std::atomic<bool> go;
  go = false;
  gwLaunchHostFunc(nullptr, [](void*) { while (!go) std::this_thread::yield(); }, nullptr);
  EXPECT_EQ(gwMemFreeAsync(p, nullptr), GW_OK);
  std::thread later([] { std::this_thread::sleep_for(std::chrono::milliseconds(5)); go = true; });
  EXPECT_EQ(gwMemAlloc(&q, big, 0), GW_OK);
  later.join();
  gwMemFree(q);
}

TEST_F(Api, RegistrationsNest) {
  std::vector<char> memory(1000);
  EXPECT_EQ(gwMemRegister(memory.data(), 1000), GW_OK);
  EXPECT_EQ(gwMemRegister(memory.data() + 100, 100), GW_OK);
  EXPECT_EQ(gwMemUnregister(memory.data()), GW_OK);
  EXPECT_EQ(gwMemGetRange(memory.data() + 150, nullptr, nullptr), GW_OK);
  EXPECT_EQ(gwMemUnregisterAsync(memory.data() + 100, nullptr), GW_OK);
  EXPECT_EQ(gwDeviceSync(), GW_OK);
  EXPECT_EQ(gwMemGetRange(memory.data() + 150, nullptr, nullptr), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(gwMemUnregister(memory.data()), GW_ERROR_INVALID_VALUE);
}

TEST_F(Api, StreamsEventsAndNativeOperations) {
  gwStream s;
  gwEvent e, f;
  ASSERT_EQ(gwStreamCreate(&s), GW_OK);
  ASSERT_EQ(gwEventCreate(&e, 0), GW_OK);
  ASSERT_EQ(gwEventCreate(&f, 0), GW_OK);
  int* p = alloc<int>(100, GW_MEM_ZERO);
  EXPECT_EQ(gwEventRecord(e, s), GW_OK);
  for (int i = 0; i < 10; i++) {
    const gwSpan span{p, 400, GW_READ_WRITE};
    EXPECT_EQ(gwLaunchNative([](void* c) {
      int* x = *static_cast<int**>(c);
      return gwParallelFor(100, 1, [](void* q, int64_t b, int64_t n, int) { for (; b < n; b++) static_cast<int*>(q)[b] += int(b); }, x);
    }, &p, sizeof p, &span, 1, s), GW_OK);
  }
  EXPECT_EQ(gwEventRecord(f, s), GW_OK);
  EXPECT_EQ(gwStreamWaitEvent(nullptr, f), GW_OK);
  EXPECT_EQ(gwStreamSync(s), GW_OK);
  EXPECT_EQ(p[99], 990);
  uint64_t submitted, completed, ns;
  EXPECT_EQ(gwStreamEpoch(s, &submitted, &completed), GW_OK);
  EXPECT_EQ(submitted, 12u);
  EXPECT_EQ(completed, 12u);
  EXPECT_EQ(gwStreamQuery(s), GW_OK);
  EXPECT_EQ(gwEventElapsedNs(e, f, &ns), GW_OK);
  EXPECT_EQ(gwEventDestroy(e), GW_OK);
  EXPECT_EQ(gwEventDestroy(f), GW_OK);
  EXPECT_EQ(gwStreamDestroy(s), GW_OK);
  gwMemFree(p);
}

TEST_F(Api, NativeErrorsAreSticky) {
  EXPECT_EQ(gwLaunchNative([](void*) { return GW_ERROR_CONTRACT; }, nullptr, 0, nullptr, 0, nullptr), GW_OK);
  EXPECT_EQ(gwDeviceSync(), GW_ERROR_CONTRACT);
  EXPECT_EQ(gwPeekError(), GW_ERROR_CONTRACT);
  EXPECT_EQ(gwResetErrors(), GW_OK);
  EXPECT_EQ(gwDeviceSync(), GW_OK);
}

TEST_F(Api, FastSyncIsRefusedInCallbacks) {
  static std::atomic<int> refused;
  refused = 0;
  gwLaunchHostFunc(nullptr, [](void*) { refused += gw_fast_sync() == GW_ERROR_NOT_PERMITTED; }, nullptr);
  gwDeviceSync();
  gwParallelFor(1, 1, [](void*, int64_t, int64_t, int) { refused += gw_fast_sync() == GW_ERROR_NOT_PERMITTED; }, nullptr);
  EXPECT_EQ(refused, 2);
}

TEST_F(Api, CountersAndReports) {
  uint64_t v;
  gwLaunchReport r;
  EXPECT_EQ(gwCounterGet("launches", &v), GW_OK);
  EXPECT_EQ(gwCounterGet("no such counter", &v), GW_ERROR_NOT_FOUND);
  EXPECT_EQ(gwGetLaunchReport(nullptr, &r), GW_ERROR_INVALID_VALUE) << "struct_size is not set";
  EXPECT_EQ(gwEnableReports(1), GW_OK);
  EXPECT_EQ(gwEnableReports(0), GW_OK);
  EXPECT_EQ(gwQuiesce(), GW_OK);
}

// Last, because the parent must have used the engine.
TEST_F(Api, TheChildOfAUsedProcessGetsErrors) {
  ASSERT_EQ(gwDeviceSync(), GW_OK);
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(20);
    void* p = nullptr;
    int x = 0;
    int bad = 0;
    bad += gwMemAlloc(&p, 100, 0) != GW_ERROR_NOT_INITIALIZED;
    bad += gwMemRegister(&x, 4) != GW_ERROR_NOT_INITIALIZED;
    bad += gwMemset(&x, 0, 4, 1, nullptr) != GW_ERROR_NOT_INITIALIZED;
    bad += gwDeviceSync() != GW_ERROR_NOT_INITIALIZED;
    bad += gwParallelFor(10, 1, [](void*, int64_t, int64_t, int) {}, nullptr) != GW_ERROR_NOT_INITIALIZED;
    bad += gwLaunchStub(&x, {1, 1, 1}, {1, 1, 1}, 0, nullptr, nullptr) != GW_ERROR_NOT_INITIALIZED;
    _exit(bad);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  EXPECT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);
  EXPECT_EQ(gwDeviceSync(), GW_OK);
}

}  // namespace
