// hello - the smallest complete program: finds its kernel in the executable, runs it, checks the result, reports when it was done (see startbench.c).
//
//   hello            code from the embedded image, CPU facts from the host file (the engine's planned path)
//   hello detect     CPU facts from detection, which is what gw::cpu() does without the host file
#include <time.h>
#include <unistd.h>

#include <cstring>

#include "aot/host.h"
#include "aot/image.h"
#include "base/abi.h"

extern "C" __attribute__((visibility("hidden"))) const char gw_hello_image[];

namespace {
alignas(64) float x[1024 + 16], y[1024 + 16];
int fail(const char* why) { (void)!write(2, why, std::strlen(why)); (void)!write(2, "\n", 1); return 1; }
}  // namespace

int main(int argc, char**) {
  using namespace gw;
  CpuCaps caps;
  if (argc > 1) caps = cpu();
  else if (!aot::recall_host(&caps)) aot::remember_host(caps = cpu());
  auto image = aot::Image::attach(gw_hello_image, SIZE_MAX);
  if (!image.ok()) return fail(image.error().detail.c_str());
  if ((*image)->bind({}) != GW_OK) return fail("bind");
  const int kernel = (*image)->find("saxpy");
  const aot::VariantEntry* best = nullptr;
  uint32_t index = 0;
  for (uint32_t v = 0; v < (*image)->variants(); v++) {
    const aot::VariantEntry& e = (*image)->variant(v);
    if (int(e.kernel) == kernel && e.isa <= uint8_t(caps.best) && (!best || e.isa > best->isa)) { best = &e; index = v; }
  }
  if (!best) return fail("no code for this CPU");
  for (int i = 0; i < 1024; i++) { x[i] = float(i); y[i] = 1; }
  struct alignas(64) { int n; float* y; const float* x; float a; char tail[96]; } params{1024, y, x, 2, {}};
  GwLaunch launch;
  launch.params = &params;
  launch.grid[0] = 4;
  launch.block[0] = 256;
  launch.nblocks = 4;
  launch.threads_per_block = 256;
  reinterpret_cast<GwBlocksFn>((*image)->entry(index, aot::kEntryBlocks))(&launch, nullptr, 0, 4);
  const uint64_t done = now_ns();
  for (int i = 0; i < 1024; i++) if (y[i] != 2 * float(i) + 1) return fail("wrong result");
  (void)!write(3, &done, 8);
  return 0;
}
