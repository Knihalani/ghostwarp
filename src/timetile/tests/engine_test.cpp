// Tier 2 from end to end: PTX of real stencils through the front end, the engine and the vector tiles, against the interpreter launch by launch.
#include <gtest/gtest.h>

#include <algorithm>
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

constexpr int kNx = 118, kNy = 57, kPitch = 128;     // cells

std::string read_file(const std::string& path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

// The parameters of launch k of a kernel: it reads grid[k % 2] and writes the other one.
struct Params {
  alignas(64) char bytes[128] = {};
  size_t size = 0;
  template <class T> void push(T v) {
    size = (size + alignof(T) - 1) / alignof(T) * alignof(T);
    std::memcpy(bytes + size, &v, sizeof v);
    size += sizeof v;
  }
};
struct Case {
  const char* kernel;
  int radius, pitch;
  Params (*params)(const float* in, float* out);
  int sources = 0;
};
const float* right_hand_side() {
  static float* f = [] {
    auto* p = static_cast<float*>(rt::arena_alloc(size_t(kNx) * kNy * 4));
    for (int i = 0; i < kNx * kNy; i++) p[i] = float(i % 37) * 0.01f - 0.2f;
    return p;
  }();
  return f;
}
const Case kCases[] = {
    {"jacobi", 1, kNx, [](const float* in, float* out) { Params p; p.push(in); p.push(out); p.push(kNx); p.push(kNy); return p; }},
    {"heat", 1, kNx, [](const float* in, float* out) { Params p; p.push(out); p.push(in); p.push(int64_t(kNx)); p.push(int64_t(kNy)); p.push(0.1f); p.push(0.75f); return p; }},
    {"wide", 2, kPitch, [](const float* in, float* out) { Params p; p.push(in); p.push(out); p.push(kNx); p.push(kNy); p.push(kPitch); return p; }},
    {"erode", 1, kNx, [](const float* in, float* out) { Params p; p.push(in); p.push(out); p.push(kNx); p.push(kNy); return p; }},
    {"poisson", 1, kNx, [](const float* in, float* out) { Params p; p.push(in); p.push(out); p.push(right_hand_side()); p.push(kNx); p.push(kNy); p.push(0.7f); return p; }, 1},
};

struct Grids {
  Grids() { for (float*& p : at) p = static_cast<float*>(rt::arena_alloc(kBytes)); }
  ~Grids() { for (float* p : at) rt::arena_free(p); }
  Grids(const Grids&) = delete;
  Grids& operator=(const Grids&) = delete;
  static constexpr size_t kBytes = size_t(kPitch) * kNy * 4;
  float* at[2];
};

}  // namespace

class RealStencils : public ::testing::TestWithParam<const char*> {
 protected:
  void SetUp() override {
    if (isa() < Isa::Avx512Base) GTEST_SKIP() << "needs AVX-512";
    const std::string ptx = read_file(std::string(GW_TIMETILE_KERNELS) + "/stencils_" + GetParam() + ".ptx");
    ASSERT_FALSE(ptx.empty());
    const std::string_view images[] = {ptx};
    auto program = jit::Program::load(images, {});
    ASSERT_TRUE(program.ok()) << program.error().detail;
    program_ = *program;
    for (int i = 0; i < kPitch * kNy; i++) got.at[0][i] = float(int(rng() % 2001) - 1000) * 0.001f;
    std::copy_n(got.at[0], kPitch * kNy, got.at[1]);  // the usual start: both have the same rim
    for (int k = 0; k < 2; k++) std::copy_n(got.at[k], kPitch * kNy, want.at[k]);
  }

  jit::Kernel* kernel(const char* name) {
    auto k = program_->kernel(name);
    if (!k.ok()) ADD_FAILURE() << name << ": " << k.error().detail;
    return k.ok() ? *k : nullptr;
  }
  static rt::LaunchOp launch_of(jit::Kernel* k, const Params& params) {
    const Dim3 block(16, 8), grid((kNx + 15) / 16, (kNy + 7) / 8);
    auto plan = k->plan(grid, block, 0, 0);
    if (!plan.ok()) { ADD_FAILURE() << plan.error().detail; return {}; }
    GwLaunch l;
    l.params = params.bytes;
    for (int a = 0; a < 3; a++) l.grid[a] = grid[a], l.block[a] = block[a];
    l.nblocks = grid.count();
    l.threads_per_block = uint32_t(block.count());
    l.plan = *plan;
    return {*plan, l};
  }
  static void interpret(jit::Kernel* k, const Params& params) {
    const rt::LaunchOp op = launch_of(k, params);
    auto v = k->ensure(*op.plan, op.launch);
    ASSERT_TRUE(v.ok()) << v.error().detail;
    ASSERT_EQ(rt::reserve_worker_memory(0, (*v)->traits.frame_bytes(op.launch.threads_per_block, op.launch.threads_per_block), 0), GW_OK);
    (*v)->blocks(&op.launch, &rt::worker_ctx(0), 0, op.launch.nblocks);
  }

  // What the pass would find in the footprints.
  static timetile::PingPong ping_pong(const Grids& g, int radius, int pitch) {
    timetile::PingPong p;
    p.inside.lo[0] = p.inside.lo[1] = uint32_t(radius);
    p.inside.hi[0] = uint32_t(kNx - radius), p.inside.hi[1] = uint32_t(kNy - radius), p.inside.hi[2] = 1;
    for (int k = 0; k < 2; k++) p.buffer[k] = {int64_t(g.at[k]), int64_t(pitch) * 4};
    return p;
  }
  // Compiles the vector tiles of the launches and runs them.
  static void run_tiles(std::span<const timetile::LaunchRef> launches, const timetile::PingPong& p, uint32_t updates, std::shared_ptr<timetile::StencilCode> code) {
    code->build(launches, p);
    timetile::StencilCode::wait_for_builds();
    ASSERT_TRUE(code->ready()) << "see the log";
    ASSERT_TRUE(timetile::buffers_fit(p, code->stencil()));
    std::vector<float> uniforms;
    for (const Slot& s : launches[0].kernel->info().slots) {
      float v = 0;
      if (s.source == Slot::Param && s.kind == ParamKind::Float) std::memcpy(&v, static_cast<const char*>(launches[0].op->launch.params) + s.offset, 4);
      uniforms.push_back(v);
    }
    ASSERT_EQ(rt::reserve_worker_memory(0, 0, timetile::vector_scratch_bytes(p, code->stencil())), GW_OK);
    ASSERT_EQ(timetile::vector_updates(updates + 1), updates);
    ASSERT_EQ(timetile::run_vector_tiles(p, updates, code->stencil(), code->rows(), uniforms.data(), launches[0].op->plan->mxcsr), rt::kNoFault);
  }
  // The last result is in buffer 0. What buffer 1 holds is up to the launches that follow.
  void expect_same(int pitch) const {
    for (int y = 0; y < kNy; y++) {
      for (int x = 0; x < kNx; x++) {
        const int i = y * pitch + x;
        ASSERT_EQ(std::memcmp(&got.at[0][i], &want.at[0][i], 4), 0) << "(" << x << ", " << y << "): " << got.at[0][i] << " instead of " << want.at[0][i];
      }
    }
  }

  std::mt19937 rng{11};
  std::shared_ptr<jit::Program> program_;
  Grids got, want;
};

class SwappedBuffers : public RealStencils {};
TEST_P(SwappedBuffers, SameMemoryAsTheInterpreter) {
  for (const Case& c : kCases) {
    SCOPED_TRACE(c.kernel);
    // The kernel before this one left the second buffers in different states, and with another pitch some of those cells are in the rim.
    for (int side = 0; side < 2; side++) std::copy_n(got.at[side], kPitch * kNy, want.at[side]);
    jit::Kernel* k = kernel(c.kernel);
    ASSERT_NE(k, nullptr);
    const Params params[2] = {c.params(got.at[0], got.at[1]), c.params(got.at[1], got.at[0])};
    const rt::LaunchOp ops[2] = {launch_of(k, params[0]), launch_of(k, params[1])};
    const timetile::LaunchRef refs[2] = {{&ops[0], nullptr, k}, {&ops[1], nullptr, k}};
    timetile::PingPong p = ping_pong(got, c.radius, c.pitch);
    p.swapped = {{0, 8}};                    // the two pointers are the first parameters of all kernels here
    auto code = std::make_shared<timetile::StencilCode>();
    const uint32_t updates = 34;
    ASSERT_NO_FATAL_FAILURE(run_tiles(refs, p, updates, code));
    EXPECT_EQ(code->stencil().radius, c.radius);
    EXPECT_EQ(int(code->stencil().sources.size()), c.sources);
    for (uint32_t u = 0; u < updates; u++) ASSERT_NO_FATAL_FAILURE(interpret(k, c.params(want.at[u % 2], want.at[1 - u % 2])));
    ASSERT_NO_FATAL_FAILURE(expect_same(c.pitch));
  }
}
INSTANTIATE_TEST_SUITE_P(Levels, SwappedBuffers, ::testing::Values("O0", "O1", "O3"));

class CopiedBack : public RealStencils {};
TEST_P(CopiedBack, SameMemoryAsTheInterpreter) {
  jit::Kernel *stencil = kernel("jacobi"), *copy = kernel("copy_back");
  ASSERT_TRUE(stencil && copy);
  // The second buffer has a rim of its own, which nobody may read.
  for (int i = 0; i < kPitch * kNy; i++) got.at[1][i] = want.at[1][i] = 1e9f;
  const auto params = [](float* const* at, int k) { Params p; p.push(at[k]); p.push(at[1 - k]); p.push(kNx); p.push(kNy); return p; };
  const Params first = params(got.at, 0), second = params(got.at, 1);
  const rt::LaunchOp ops[2] = {launch_of(stencil, first), launch_of(copy, second)};
  const timetile::LaunchRef refs[2] = {{&ops[0], nullptr, stencil}, {&ops[1], nullptr, copy}};
  timetile::PingPong p = ping_pong(got, 1, kNx);
  p.per_update = 2;
  auto code = std::make_shared<timetile::StencilCode>();
  const uint32_t updates = 40;
  ASSERT_NO_FATAL_FAILURE(run_tiles(refs, p, updates, code));
  for (uint32_t u = 0; u < updates; u++) {
    ASSERT_NO_FATAL_FAILURE(interpret(stencil, params(want.at, 0)));
    ASSERT_NO_FATAL_FAILURE(interpret(copy, params(want.at, 1)));
  }
  ASSERT_NO_FATAL_FAILURE(expect_same(kNx));
  for (int x = 0; x < kNx; x++) ASSERT_EQ(got.at[1][x], 1e9f) << "the rim of the second buffer was written";

  // Something else than a copy is not taken for one.
  const rt::LaunchOp wrong[2] = {ops[0], launch_of(kernel("erode"), second)};
  const timetile::LaunchRef wrong_refs[2] = {{&wrong[0], nullptr, stencil}, {&wrong[1], nullptr, kernel("erode")}};
  auto other = std::make_shared<timetile::StencilCode>();
  other->build(wrong_refs, p);
  timetile::StencilCode::wait_for_builds();
  EXPECT_FALSE(other->ready());
}
INSTANTIATE_TEST_SUITE_P(Levels, CopiedBack, ::testing::Values("O1", "O3"));
