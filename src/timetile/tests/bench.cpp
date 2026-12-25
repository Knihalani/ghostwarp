// timetile_bench - speed of the vector tiles on an unmodified CUDA Jacobi (kernels/stencils.cu). By hand, under tools/cpu-lock exclusive.
//   timetile_bench [cells per side] [launches] [repeats] [random|front]
// random: cells that never settle, so all work is done. front: zeros with a hot rim, as most programs start: denormals travel ahead of the front, and most
// cells do not change for a long time.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>

#include "base/cpu.h"
#include "jit/engine.h"
#include "runtime/arena.h"
#include "runtime/pool.h"
#include "timetile/vector_tiles.h"

using namespace gw;

namespace {

struct alignas(64) Params { const float* in; float* out; int32_t nx, ny; char tail[104]; };

void fill(float* cells, int n, bool front) {
  std::minstd_rand rng(1);
  for (int y = 0; y < n; y++) {
    for (int x = 0; x < n; x++) {
      const bool rim = x == 0 || y == 0 || x == n - 1 || y == n - 1;
      cells[size_t(y) * size_t(n) + size_t(x)] = front ? (rim ? 1.0f : 0.0f) : float(rng() % 4096) * (1.0f / 4096);
    }
  }
}

}  // namespace

int main(int argc, char** argv) {
  const int n = argc > 1 ? std::atoi(argv[1]) : 4096, repeats = argc > 3 ? std::atoi(argv[3]) : 3;
  const uint32_t launches = timetile::vector_updates(uint32_t(argc > 2 ? std::atoi(argv[2]) : 128) + 1);
  const bool front = argc > 4 && !std::strcmp(argv[4], "front");
  if (isa() < Isa::Avx512Base || n < 16 || !launches) return std::fprintf(stderr, "needs AVX-512, at least 16 cells per side and 4 launches\n"), 1;

  std::ifstream file(GW_TIMETILE_KERNELS "/stencils_O3.ptx");
  std::stringstream text;
  text << file.rdbuf();
  const std::string ptx = text.str();
  const std::string_view images[] = {ptx};
  auto program = jit::Program::load(images, {});
  if (!program.ok()) return std::fprintf(stderr, "%s\n", program.error().detail.c_str()), 1;
  auto kernel = (*program)->kernel("jacobi");
  if (!kernel.ok()) return std::fprintf(stderr, "%s\n", kernel.error().detail.c_str()), 1;
  const Dim3 block(16, 16), grid(uint32_t(n + 15) / 16, uint32_t(n + 15) / 16);
  auto plan = (*kernel)->plan(grid, block, 0, 0);
  if (!plan.ok()) return std::fprintf(stderr, "%s\n", plan.error().detail.c_str()), 1;

  const size_t bytes = size_t(n) * size_t(n) * 4;
  float* cells[2];
  for (float*& c : cells) c = static_cast<float*>(rt::arena_alloc(bytes));
  timetile::PingPong p;
  p.launches = launches;
  p.inside.lo[0] = p.inside.lo[1] = 1;
  p.inside.hi[0] = p.inside.hi[1] = uint32_t(n - 1);
  p.inside.hi[2] = 1;
  p.key = "bench";
  p.swapped = {{0, 8}};
  for (int k = 0; k < 2; k++) p.buffer[k] = {int64_t(cells[k]), int64_t(n) * 4};
  Params params{cells[0], cells[1], n, n, {}};
  GwLaunch l;
  l.params = &params;
  for (int a = 0; a < 3; a++) l.grid[a] = grid[a], l.block[a] = block[a];
  l.nblocks = grid.count();
  l.threads_per_block = uint32_t(block.count());
  l.plan = *plan;
  const rt::LaunchOp op{*plan, l};
  auto code = std::make_shared<timetile::StencilCode>();
  const timetile::LaunchRef first{&op, nullptr, *kernel};
  code->build(std::span(&first, 1), p);
  timetile::StencilCode::wait_for_builds();
  if (!code->ready()) return std::fprintf(stderr, "no code: see GW_LOG=2\n"), 1;
  const std::vector<float> uniforms((*kernel)->info().slots.size(), 0.0f);
  if (rt::reserve_worker_memory(0, 0, timetile::vector_scratch_bytes(p, code->stencil())) != GW_OK) return 1;

  double best = 0;
  for (int r = 0; r < repeats; r++) {
    fill(cells[0], n, front);
    std::memcpy(cells[1], cells[0], bytes);
    const uint64_t t0 = now_ns();
    if (timetile::run_vector_tiles(p, launches, code->stencil(), code->rows(), uniforms.data(), (*plan)->mxcsr) != rt::kNoFault) return 1;
    const double rate = double(n - 2) * double(n - 2) * launches / double(now_ns() - t0);
    std::printf("%s%.2f", r ? " " : "", rate);
    best = std::max(best, rate);
  }
  std::printf("  Gcell/s; best %.2f, %d x %d, %u launches, %u slots, %s cells\n", best, n, n, launches, rt::num_slots(), front ? "front" : "random");
  return 0;
}
