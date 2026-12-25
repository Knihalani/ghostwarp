// hello_engine - the program of hello.cpp again, but through the real engine: PTX text -> Program -> Kernel -> plan -> variant -> run. What a CUDA program pays for its
// first kernel, apart from the API layer. The code generator is the direct back end of this module.
//
// Start-up depends on the code cache: point GW_CACHE to an empty directory for a first run, and keep the directory for later runs. With an argument the program waits
// for the background compile, so that the next run finds its code, and tells which back end ran and whether LLVM was needed.
#include <unistd.h>

#include <cstdio>
#include <cstring>

#include "aot/direct.h"
#include "aot/lazy/lazy.h"
#include "base/abi.h"
#include "base/cpu.h"
#include "jit/engine.h"

namespace {
constexpr std::string_view kPtx = R"(
.version 7.0
.target sm_70
.address_size 64
.visible .entry saxpy(.param .u32 n, .param .u64 y, .param .u64 x, .param .f32 a) {
  .reg .pred %p<2>;
  .reg .f32 %f<5>;
  .reg .b32 %r<6>;
  .reg .b64 %rd<8>;
  ld.param.u32 %r1, [n];
  ld.param.u64 %rd1, [y];
  ld.param.u64 %rd2, [x];
  ld.param.f32 %f1, [a];
  mov.u32 %r2, %ctaid.x;
  mov.u32 %r3, %ntid.x;
  mov.u32 %r4, %tid.x;
  mad.lo.s32 %r5, %r2, %r3, %r4;
  setp.ge.s32 %p1, %r5, %r1;
  @%p1 bra done;
  cvta.to.global.u64 %rd3, %rd1;
  cvta.to.global.u64 %rd4, %rd2;
  mul.wide.s32 %rd5, %r5, 4;
  add.s64 %rd6, %rd4, %rd5;
  ld.global.f32 %f2, [%rd6];
  add.s64 %rd7, %rd3, %rd5;
  ld.global.f32 %f3, [%rd7];
  fma.rn.f32 %f4, %f1, %f2, %f3;
  st.global.f32 [%rd7], %f4;
done:
  ret;
}
)";
alignas(64) float x[1024 + 16], y[1024 + 16];
gw::WorkerCtx worker;               // no scratch memory: this kernel needs none
int fail(const std::string& why) { std::fprintf(stderr, "%s\n", why.c_str()); return 1; }
}  // namespace

int main(int argc, char**) {
  using namespace gw;
  jit::Engine::get().register_backend(aot::make_direct_backend());
  const std::string_view images[] = {kPtx};
  auto program = jit::Program::load(images, {});
  if (!program.ok()) return fail(program.error().detail);
  auto kernel = (*program)->kernel("saxpy");
  if (!kernel.ok()) return fail(kernel.error().detail);
  for (int i = 0; i < 1024; i++) { x[i] = float(i); y[i] = 1; }
  struct alignas(64) { int n; float* y; const float* x; float a; char tail[96]; } params{1024, y, x, 2, {}};
  GwLaunch launch;
  launch.params = &params;
  launch.grid[0] = 4;
  launch.block[0] = 256;
  launch.nblocks = 4;
  launch.threads_per_block = 256;
  auto plan = (*kernel)->plan({4, 1, 1}, {256, 1, 1}, 0, 0);
  if (!plan.ok()) return fail(plan.error().detail);
  launch.plan = *plan;
  auto code = (*kernel)->ensure(**plan, launch);
  if (!code.ok()) return fail(code.error().detail);
  (*code)->blocks(&launch, &worker, 0, 4);
  const uint64_t done = now_ns();
  for (int i = 0; i < 1024; i++) if (y[i] != 2 * float(i) + 1) return fail("wrong result");
  (void)!write(3, &done, 8);
  if (argc > 1) {
    jit::Engine::get().wait_idle();
    const auto c = jit::Engine::get().counters();
    std::printf("%s, %llu compiles, %llu disk hits, LLVM %s\n", jit::backend_name((*code)->spec.backend), (unsigned long long)c.compiles, (unsigned long long)c.disk_hits,
                aot::library_loaded() ? "loaded" : "not loaded");
  }
  std::fflush(stdout);
  _exit(0);                          // the exit of a program is not the subject, and background compiles may be running
}
