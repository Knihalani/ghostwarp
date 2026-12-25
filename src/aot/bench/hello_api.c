/* hello_api - the smallest program that uses a GPU, written against the public C API: load a module, allocate, copy in, launch, copy out. What a CUDA hello-kernel
 * program does below its API layer. Built twice, for libghostwarp.so as it is and for the form that loads LLVM on demand; run it with startbench.
 *
 * Start-up depends on the code cache: point GW_CACHE to an empty directory for a first run, and keep the directory for later runs. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "ghostwarp/ghostwarp.h"

static const char ptx[] =
    ".version 7.0\n.target sm_70\n.address_size 64\n"
    ".visible .entry saxpy(.param .u32 n, .param .u64 y, .param .u64 x, .param .f32 a) {\n"
    "  .reg .pred %p<2>;\n  .reg .f32 %f<5>;\n  .reg .b32 %r<6>;\n  .reg .b64 %rd<8>;\n"
    "  ld.param.u32 %r1, [n];\n  ld.param.u64 %rd1, [y];\n  ld.param.u64 %rd2, [x];\n  ld.param.f32 %f1, [a];\n"
    "  mov.u32 %r2, %ctaid.x;\n  mov.u32 %r3, %ntid.x;\n  mov.u32 %r4, %tid.x;\n  mad.lo.s32 %r5, %r2, %r3, %r4;\n"
    "  setp.ge.s32 %p1, %r5, %r1;\n  @%p1 bra done;\n"
    "  cvta.to.global.u64 %rd3, %rd1;\n  cvta.to.global.u64 %rd4, %rd2;\n  mul.wide.s32 %rd5, %r5, 4;\n"
    "  add.s64 %rd6, %rd4, %rd5;\n  ld.global.f32 %f2, [%rd6];\n  add.s64 %rd7, %rd3, %rd5;\n  ld.global.f32 %f3, [%rd7];\n"
    "  fma.rn.f32 %f4, %f1, %f2, %f3;\n  st.global.f32 [%rd7], %f4;\ndone:\n  ret;\n}\n";

static float x[1024], y[1024];

#define CHECK(call) do { \
    gwResult r_ = (call); \
    if (r_ != GW_OK) { char d_[256]; gwGetLastErrorDetail(d_, sizeof d_); fprintf(stderr, "%s: %s: %s\n", #call, gwErrorName(r_), d_); return 1; } \
  } while (0)

int main(void) {
  gwModule module;
  gwFunction saxpy;
  void *dx, *dy;
  struct { int n; int pad; void* y; void* x; float a; } args;
  const gwDim3 grid = {4, 1, 1}, block = {256, 1, 1};
  struct timespec t;
  uint64_t done;
  int i;
  for (i = 0; i < 1024; i++) { x[i] = (float)i; y[i] = 1; }
  CHECK(gwModuleLoadData(&module, ptx, sizeof ptx, NULL));
  CHECK(gwModuleGetFunction(&saxpy, module, "saxpy"));
  CHECK(gwMemAlloc(&dx, sizeof x, GW_MEM_DEVICE));
  CHECK(gwMemAlloc(&dy, sizeof y, GW_MEM_DEVICE));
  CHECK(gwMemcpy(dx, x, sizeof x, GW_STREAM_BLOCKING));
  CHECK(gwMemcpy(dy, y, sizeof y, GW_STREAM_BLOCKING));
  memset(&args, 0, sizeof args);
  args.n = 1024;
  args.y = dy;
  args.x = dx;
  args.a = 2;
  CHECK(gwLaunch(saxpy, grid, block, 0, &args, 28, NULL));
  CHECK(gwDeviceSync());
  clock_gettime(CLOCK_MONOTONIC, &t);
  done = (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
  CHECK(gwMemcpy(y, dy, sizeof y, GW_STREAM_BLOCKING));
  for (i = 0; i < 1024; i++) if (y[i] != 2 * (float)i + 1) { fprintf(stderr, "wrong result\n"); return 1; }
  (void)!write(3, &done, 8);
  return 0;
}
