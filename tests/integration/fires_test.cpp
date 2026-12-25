// fires_test.cpp - does each part of the engine do its work on the kernels it was made for?
//
// A back end or a pass that refuses is no error: the next one takes over, the result is right, and the program is ten times slower. No other test would
// notice. So these run real compiler output through the public API, compare with plain host loops, and then ask the reports and counters who did the work.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

#include "ghostwarp/ghostwarp.h"

namespace {

#define OK(call) ASSERT_EQ(call, GW_OK) << detail()

std::string detail() {
  char text[1024] = "";
  gwGetLastErrorDetail(text, sizeof text);
  return text;
}

uint64_t counter(const char* name) {
  uint64_t v = 0;
  EXPECT_EQ(gwCounterGet(name, &v), GW_OK) << name;
  return v;
}

std::string passes_of(const gwLaunchReport& r) {
  std::string s;
  for (uint32_t bit = 0; const char* name = gwPassName(bit); bit++) if (r.passes >> bit & 1) s += std::string(s.empty() ? "" : ",") + name;
  return s;
}

// What clang makes of the CUDA kernels in the corpus of module ptx.
struct Program {
  gwModule module = nullptr;
  explicit Program(const std::string& file) {
    std::ifstream in(std::string(GW_CORPUS "/") + file);
    std::stringstream text;
    text << in.rdbuf();
    EXPECT_FALSE(text.str().empty()) << file;
    load(text.str());
  }
  struct Text { std::string ptx; };
  explicit Program(const Text& t) { load(t.ptx); }
  ~Program() { EXPECT_EQ(gwModuleUnload(module), GW_OK); }
  void load(const std::string& ptx) { EXPECT_EQ(gwModuleLoadData(&module, ptx.data(), ptx.size(), nullptr), GW_OK) << detail(); }
  gwFunction operator[](const char* name) const {
    gwFunction f = nullptr;
    EXPECT_EQ(gwModuleGetFunction(&f, module, name), GW_OK) << name << ": " << detail();
    return f;
  }
};

// Device memory that starts as a copy of a host vector.
template <class T> struct Buffer {
  T* p = nullptr;
  size_t n;
  explicit Buffer(const std::vector<T>& v) : n(v.size()) {
    EXPECT_EQ(gwMemAlloc(reinterpret_cast<void**>(&p), n * sizeof(T), 0), GW_OK) << detail();
    EXPECT_EQ(gwMemcpy(p, v.data(), n * sizeof(T), nullptr), GW_OK) << detail();
  }
  ~Buffer() { EXPECT_EQ(gwMemFree(p), GW_OK); }
  std::vector<T> read() const {
    std::vector<T> v(n);
    EXPECT_EQ(gwMemcpy(v.data(), p, n * sizeof(T), nullptr), GW_OK) << detail();
    return v;
  }
};

template <class... A> void launch(gwFunction f, gwDim3 grid, gwDim3 block, A... args) {
  void* list[] = {&args...};
  OK(gwLaunchArgs(f, grid, block, 0, list, nullptr));
}

gwLaunchReport last_report() {
  gwLaunchReport r{};
  r.struct_size = sizeof r;
  EXPECT_EQ(gwDeviceSync(), GW_OK) << detail();
  EXPECT_EQ(gwGetLaunchReport(nullptr, &r), GW_OK) << detail();
  return r;
}

std::vector<float> ramp(size_t n, float scale, float shift = 0) {
  std::vector<float> v(n);
  for (size_t i = 0; i < n; i++) v[i] = float(int(i * 2654435761u >> 16 & 1023) - 512) * scale + shift;
  return v;
}

class Fires : public testing::Test {
 protected:
  void SetUp() override { OK(gwEnableReports(1)); OK(gwCounterResetAll()); }
  // The first launch takes whatever code is there soonest, and after that variants compete for some time. What counts is who runs a kernel in the long run.
  void expect_vectorised(const std::function<void()>& run) {
    constexpr int kLaunches = 600, kLast = 50;
    int vectorised = 0;
    gwLaunchReport r{};
    for (int k = 0; k < kLaunches; k++) {
      run();
      if (k % 50 == 0) EXPECT_EQ(gwQuiesce(), GW_OK) << detail();  // code that is being compiled takes part from now on
      r = last_report();
      EXPECT_EQ(r.used_contract, 0u);
      vectorised += k >= kLaunches - kLast && !std::strcmp(r.backend, "wfv") && r.lanes >= 4;
    }
    EXPECT_GE(vectorised, kLast * 9 / 10) << "the last launch ran on " << r.backend << " with " << r.lanes << " lanes";
  }
  void expect_pass(const gwLaunchReport& r, const std::string& pass) {
    EXPECT_NE(("," + passes_of(r) + ",").find("," + pass + ","), std::string::npos) << "passes: '" << passes_of(r) << "', back end " << r.backend;
  }
};

}  // namespace

// ---- the vectoriser ----------------------------------------------------------------------------------------------------------

TEST_F(Fires, VectoriserOnDivergentLoops) {
  Program p("O3_sm70/03_mandelbrot.ptx");
  constexpr int w = 256, h = 64, most = 200;
  constexpr float x0 = -2.0f, y0 = -0.3125f, d = 0x1p-7f;
  std::vector<unsigned char> want(w * h);
  for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
    // With the fused operations that clang chose.
    const float cx = std::fma(float(i), d, x0), cy = std::fma(float(j), d, y0);
    float x = 0, y = 0;
    int it = 0;
    do {
      const float next = cx + (x * x - y * y);
      y = std::fma(x + x, y, cy);
      x = next;
      it++;
    } while (std::fma(x, x, y * y) < 4.0f && it < most);
    want[size_t(j * w + i)] = it == most ? 0 : (unsigned char)(255 - it);
  }
  Buffer<unsigned char> out(std::vector<unsigned char>(w * h));
  expect_vectorised([&] { launch(p["_Z6mandelPhiifffi"], {w / 16, h / 16, 1}, {16, 16, 1}, out.p, w, h, x0, y0, d, most); });
  EXPECT_EQ(out.read(), want);
}

TEST_F(Fires, VectoriserOnBarriersAndSharedMemory) {
  Program p("O3_sm70/06_scan.ptx");
  constexpr uint32_t n = 512, blocks = 24;
  std::vector<int> in(n * blocks), want(in.size());
  for (size_t i = 0; i < in.size(); i++) in[i] = int(i * 7 % 23) - 9;
  for (uint32_t b = 0; b < blocks; b++) std::exclusive_scan(&in[b * n], &in[b * n] + n, &want[b * n], 0);
  Buffer<int> x(in), y(std::vector<int>(in.size()));
  expect_vectorised([&] { launch(p["_Z13scan_blellochPKiPi"], {blocks, 1, 1}, {n / 2, 1, 1}, x.p, y.p); });
  EXPECT_EQ(y.read(), want);
}

// Vector and scalar code are within some 5 % of each other here, so either may win. The interpreter may not.
TEST_F(Fires, CompiledCodeOnAtomics) {
  Program p("O3_sm70/05_histogram.ptx");
  std::vector<unsigned char> in(100000);
  std::vector<unsigned> want(256);
  for (size_t i = 0; i < in.size(); i++) want[in[i] = (unsigned char)(i * i >> 5)]++;
  Buffer<unsigned char> x(in);
  Buffer<unsigned> bins(std::vector<unsigned>(256));
  constexpr int launches = 100;
  for (int i = 0; i < launches; i++) {
    launch(p["_Z11hist_sharedPKhPji"], {64, 1, 1}, {128, 1, 1}, x.p, bins.p, int(in.size()));
    const std::string backend = last_report().backend;
    EXPECT_TRUE(backend == "wfv" || backend == "scalar") << "launch " << i << " ran on " << backend;
  }
  for (unsigned& w : want) w *= unsigned(launches);
  EXPECT_EQ(bins.read(), want);
}

// Few instructions, but many trips: the interpreter used to bid as if every loop ran once, won, and kept kernels like this one for good.
TEST_F(Fires, CompiledCodeOnLongLoops) {
  Program p(Program::Text{R"(.version 7.0
.target sm_70
.address_size 64
.visible .entry stir(.param .u64 py, .param .u32 pn)
{
  .reg .u64 %d<4>; .reg .u32 %r<8>; .reg .pred %p<2>;
  ld.param.u64 %d0, [py]; ld.param.u32 %r0, [pn];
  cvta.to.global.u64 %d0, %d0;
  mov.u32 %r1, %tid.x; add.u32 %r2, %r1, 1; mov.u32 %r3, 0;
loop:
  shl.b32 %r4, %r2, 13; xor.b32 %r2, %r2, %r4;
  shr.u32 %r4, %r2, 17; xor.b32 %r2, %r2, %r4;
  shl.b32 %r4, %r2, 5; xor.b32 %r2, %r2, %r4;
  add.u32 %r3, %r3, 1;
  setp.lt.u32 %p1, %r3, %r0;
  @%p1 bra loop;
  mul.wide.u32 %d1, %r1, 4; add.s64 %d2, %d0, %d1;
  st.global.u32 [%d2], %r2;
  ret;
}
)"});
  constexpr unsigned threads = 256, trips = 50000;
  Buffer<unsigned> y{std::vector<unsigned>(threads)};
  launch(p["stir"], {1, 1, 1}, {threads, 1, 1}, y.p, trips);
  EXPECT_STRNE(last_report().backend, "interp");
  std::vector<unsigned> want(threads);
  for (unsigned i = 0; i < threads; i++) {
    unsigned x = i + 1;
    for (unsigned k = 0; k < trips; k++) x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    want[i] = x;
  }
  EXPECT_EQ(y.read(), want);
}

// ---- the planner's passes ----------------------------------------------------------------------------------------------------

TEST_F(Fires, LiftingOnTripleLoopMatmul) {
  Program p("O3_sm70/01_matmul.ptx");
  constexpr int n = 320;
  const std::vector<float> a = ramp(n * n, 0.125f), b = ramp(n * n, 0.25f, 1);  // products and sums are exact
  Buffer<float> x(a), y(b), z(std::vector<float>(n * n));
  for (int k = 0; k < 4; k++) { launch(p["_Z6matmulPKfS0_Pfi"], {n / 16, n / 16, 1}, {16, 16, 1}, x.p, y.p, z.p, n); OK(gwQuiesce()); }
  expect_pass(last_report(), "lift");
  std::vector<float> want(n * n);
  for (int i = 0; i < n; i++) for (int k = 0; k < n; k++) for (int j = 0; j < n; j++) want[size_t(i * n + j)] += a[size_t(i * n + k)] * b[size_t(k * n + j)];
  EXPECT_EQ(z.read(), want);
}

TEST_F(Fires, TimeTilingOnPingPongJacobi) {
  Program p("O3_sm70/07_stencil.ptx");
  constexpr int n = 1024, steps = 64;
  std::vector<float> a = ramp(n * n, 0.5f), b = a;
  Buffer<float> x(a), y(b);
  const gwFunction f = p["_Z8jacobi2dPKfPfii"];
  for (int k = 0; k < steps; k++) launch(f, {n / 32, n / 32, 1}, {32, 32, 1}, k % 2 ? y.p : x.p, k % 2 ? x.p : y.p, n, n);
  const gwLaunchReport r = last_report();
  expect_pass(r, "time-tile");
  EXPECT_GT(counter("timetile.launches"), uint64_t(steps / 2));
  for (int k = 0; k < steps; k++) {
    const std::vector<float>& s = k % 2 ? b : a;
    std::vector<float>& d = k % 2 ? a : b;
    for (int j = 1; j < n - 1; j++) for (int i = 1; i < n - 1; i++) {
      const size_t c = size_t(j * n + i);
      d[c] = 0.25f * (s[c - 1] + s[c + 1] + s[c - n] + s[c + n]);
    }
  }
  const std::vector<float> got = x.read();
  EXPECT_EQ(std::memcmp(got.data(), a.data(), a.size() * 4), 0);
}

// Two kernels take turns in a chain through temporaries: y[i] = x[i] * 0.5 + 1 and y[i] = x[i] * x[i] - 1.
std::string map_kernel(const std::string& name, const std::string& body) {
  return ".visible .entry " + name + R"((.param .u64 px, .param .u64 py, .param .u32 pn)
{
  .reg .u64 %d<6>; .reg .u32 %r<6>; .reg .f32 %f<4>; .reg .pred %p<2>;
  ld.param.u64 %d0, [px]; ld.param.u64 %d1, [py]; ld.param.u32 %r0, [pn];
  cvta.to.global.u64 %d0, %d0; cvta.to.global.u64 %d1, %d1;
  mov.u32 %r1, %ctaid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %tid.x;
  mad.lo.s32 %r4, %r1, %r2, %r3;
  setp.ge.s32 %p1, %r4, %r0;
  @%p1 bra done;
  mul.wide.s32 %d2, %r4, 4; add.s64 %d3, %d0, %d2; add.s64 %d4, %d1, %d2;
  ld.global.f32 %f1, [%d3];
  )" + body + R"(
  st.global.f32 [%d4], %f2;
done:
  ret;
}
)";
}

TEST_F(Fires, FusionOnChainsOfMaps) {
  Program p(Program::Text{".version 7.0\n.target sm_70\n.address_size 64\n" + map_kernel("halve", "mul.f32 %f2, %f1, 0f3F000000; add.f32 %f2, %f2, 0f3F800000;") +
                          map_kernel("square", "mul.f32 %f2, %f1, %f1; sub.f32 %f2, %f2, 0f3F800000;")});
  constexpr int n = 4 << 20, length = 6;
  const std::vector<float> in = ramp(n, 0.001f);
  std::vector<std::unique_ptr<Buffer<float>>> t;
  for (int k = 0; k <= length; k++) t.push_back(std::make_unique<Buffer<float>>(k ? std::vector<float>(n) : in));
  const gwFunction halve = p["halve"], square = p["square"];
  for (int round = 0; round < 3; round++) {
    for (int k = 0; k < length; k++) launch(k % 2 ? square : halve, {n / 256, 1, 1}, {256, 1, 1}, t[size_t(k)]->p, t[size_t(k + 1)]->p, n);
    OK(gwQuiesce());
  }
  // Both passes run such a chain tile by tile, and the one that expects to be faster gets it.
  const std::string passes = passes_of(last_report());
  EXPECT_TRUE(passes == "fuse" || passes == "time-tile") << "passes: '" << passes << "'";
  EXPECT_GE(counter("launches.fused"), uint64_t(length));
  std::vector<float> want = in;
  for (int k = 0; k < length; k++) for (float& v : want) { const float product = k % 2 ? v * v : v * 0.5f; v = k % 2 ? product - 1 : product + 1; }
  EXPECT_EQ(t[length]->read(), want);
}
