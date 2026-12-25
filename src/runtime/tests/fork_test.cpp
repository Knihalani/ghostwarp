// A child made by fork() may use ghostwarp only if the parent had not.
#include <sys/wait.h>
#include <unistd.h>

#include "ghostwarp/fastpath.h"
#include "runtime/arena.h"
#include "runtime/device.h"
#include "support/gw_test.h"

using namespace gw;

namespace {

// Runs fn in a child and returns its exit code.
template <class Fn> int in_child(const Fn& fn) {
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(20);
    _exit(fn());
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : 1000 + WTERMSIG(status);
}

int use_device() {
  uint32_t* p = static_cast<uint32_t*>(rt::arena_alloc(1000));
  if (!p) return 1;
  if (rt::Device::get().set(p, 7, 4, 250, 0, false) != GW_OK) return 2;
  if (rt::Device::get().sync(0) != GW_OK) return 3;
  return p[249] == 7 ? 0 : 4;
}

// One test, because the order matters and each half changes the state of the process.
TEST(Fork, ChildrenOfAFreshParentWorkOthersAreRefused) {
  EXPECT_EQ(in_child(use_device), 0);
  ASSERT_EQ(use_device(), 0);
  gw_tls.imm_left = 100;             // as if the parent had been in immediate mode
  EXPECT_EQ(in_child([] {
    if (gw_tls.imm_left != 0) return 1;
    int x;
    rt::Device& d = rt::Device::get();
    if (d.set(&x, 1, 4, 1, 0, true) != GW_ERROR_NOT_INITIALIZED) return 2;
    if (d.sync_all() != GW_ERROR_NOT_INITIALIZED || gw_fast_sync() != GW_ERROR_NOT_INITIALIZED) return 3;
    if (d.sticky_error() != GW_ERROR_NOT_INITIALIZED) return 4;
    if (rt::fault_code(rt::parallel_for(9, 1, [](void*, uint32_t, uint32_t, uint32_t) {}, nullptr)) != GW_ERROR_NOT_INITIALIZED) return 5;
    return 0;
  }), 0);
  gw_tls.imm_left = 0;
  EXPECT_EQ(use_device(), 0) << "the parent goes on";
}

}  // namespace
