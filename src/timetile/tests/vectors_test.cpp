// Temporal vectors: reading a stencil out of kernel IR, and sweeping blocks of launches against the launches one by one.
#include <gtest/gtest.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <random>

#include "base/cpu.h"
#include "support/mini_jit.h"
#include "timetile/activity.h"
#include "timetile/row_code.h"
#include "timetile/stencil.h"
#include "timetile/temporal.h"
#include "timetile/vector_tiles.h"

using namespace gw;
using timetile::Stencil;
using timetile::StencilNode;

namespace {

// ---- kernels ----

struct Params { float *a, *b; int32_t nx, ny; float k; };
KernelInfo stencil_info() {
  KernelInfo k;
  k.name = "stencil";
  k.params = {{0, 8, 8, ParamKind::Pointer}, {8, 8, 8, ParamKind::Pointer}, {16, 4, 4, ParamKind::Int}, {20, 4, 4, ParamKind::Int}, {24, 4, 4, ParamKind::Float}};
  k.param_bytes = 28;
  k.slots = {{Slot::Param, ParamKind::Pointer, 8, 0, 0}, {Slot::Param, ParamKind::Pointer, 8, 1, 8}, {Slot::Param, ParamKind::Int, 4, 2, 16}, {Slot::Param, ParamKind::Int, 4, 3, 20},
             {Slot::Param, ParamKind::Float, 4, 4, 24}};
  k.gid_only = true;
  return k;
}

// The position (x, y), the parameters and a guard that keeps `rim` cells away from the edges; `body` ends with a branch to %done.
std::string kernel(int rim, const std::string& body) {
  const std::string r = std::to_string(rim);
  return R"(
define void @stencil(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %a = load i64, ptr %params, align 8, !invariant.load !0
  %pb = getelementptr i8, ptr %params, i64 8
  %b = load i64, ptr %pb, align 8, !invariant.load !0
  %pnx = getelementptr i8, ptr %params, i64 16
  %nx = load i32, ptr %pnx, align 4, !invariant.load !0
  %pny = getelementptr i8, ptr %params, i64 20
  %ny = load i32, ptr %pny, align 4, !invariant.load !0
  %pk = getelementptr i8, ptr %params, i64 24
  %k = load float, ptr %pk, align 4, !invariant.load !0
  %cx = call i32 @gw.ctaid.x()
  %wx = call i32 @gw.ntid.x()
  %tx = call i32 @gw.tid.x()
  %mx = mul i32 %cx, %wx
  %x = add i32 %mx, %tx
  %cy = call i32 @gw.ctaid.y()
  %wy = call i32 @gw.ntid.y()
  %ty = call i32 @gw.tid.y()
  %my = mul i32 %cy, %wy
  %y = add i32 %my, %ty
  %x0 = add i32 %x, -)" + r + R"(
  %nx2 = add i32 %nx, -)" + std::to_string(2 * rim) + R"(
  %xin = icmp ult i32 %x0, %nx2
  %y0 = add i32 %y, -)" + r + R"(
  %ny2 = add i32 %ny, -)" + std::to_string(2 * rim) + R"(
  %yin = icmp ult i32 %y0, %ny2
  %in = and i1 %xin, %yin
  br i1 %in, label %body, label %done
body:
  %row = mul i32 %y, %nx
  %cell = add i32 %row, %x
  %cell64 = sext i32 %cell to i64
  %off = shl i64 %cell64, 2
  %pin = inttoptr i64 %a to ptr
  %pout = inttoptr i64 %b to ptr
  %out = getelementptr i8, ptr %pout, i64 %off
)" + body + R"(
done:
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
declare i32 @gw.ctaid.y() #0
declare i32 @gw.ntid.y() #0
declare i32 @gw.tid.y() #0
declare float @llvm.fma.f32(float, float, float) #0
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
)";
}

// b = k * (left + right + up + down)
const std::string kJacobiBody = R"(
  %c = getelementptr i8, ptr %pin, i64 %off
  %pw = getelementptr i8, ptr %c, i64 -4
  %pe = getelementptr i8, ptr %c, i64 4
  %up = sub i32 %cell, %nx
  %up64 = sext i32 %up to i64
  %pn = getelementptr float, ptr %pin, i64 %up64
  %down = add i32 %cell, %nx
  %down64 = sext i32 %down to i64
  %ps = getelementptr float, ptr %pin, i64 %down64
  %w = load float, ptr %pw, align 4
  %e = load float, ptr %pe, align 4
  %n = load float, ptr %pn, align 4
  %s = load float, ptr %ps, align 4
  %s1 = fadd float %w, %e
  %s2 = fadd float %s1, %n
  %s3 = fadd float %s2, %s
  %v = fmul float %k, %s3
  store float %v, ptr %out, align 4
  br label %done
)";

// Sum over the 5 cells from x - 2 to x + 2, in a loop; negative sums are cut off.
const std::string kLoopBody = R"(
  br label %loop
loop:
  %d = phi i32 [ -2, %body ], [ %d1, %loop ]
  %sum = phi float [ 0.0, %body ], [ %sum1, %loop ]
  %i = add i32 %cell, %d
  %i64 = sext i32 %i to i64
  %p = getelementptr float, ptr %pin, i64 %i64
  %v = load float, ptr %p, align 4
  %sum1 = fadd float %sum, %v
  %d1 = add nsw i32 %d, 1
  %more = icmp slt i32 %d1, 3
  br i1 %more, label %loop, label %end
end:
  %neg = fcmp olt float %sum1, 0.0
  %r = select i1 %neg, float 0.0, float %sum1
  store float %r, ptr %out, align 4
  br label %done
)";

struct Read {
  explicit Read(const std::string& ir, int rim, uint32_t nx = 96, uint32_t ny = 64) {
    // Addresses are only calculated with.
    params.p = {reinterpret_cast<float*>(uintptr_t(0x10000000)), reinterpret_cast<float*>(uintptr_t(0x20000000)), int32_t(nx), int32_t(ny), 0.25f};
    launch.params = &params;
    launch.grid[0] = nx / 32, launch.grid[1] = ny / 16, launch.grid[2] = 1;
    launch.block[0] = 32, launch.block[1] = 16, launch.block[2] = 1;
    const uint32_t r = uint32_t(rim);
    const Box3 inside{{r, r, 0}, {nx - r, ny - r, 1}};
    llvm::LLVMContext ctx;
    auto m = gwt::parse_ir(ir, ctx);
    const KernelInfo info = stencil_info();
    auto s = timetile::read_stencil(*m->getFunction("stencil"), info, launch, inside, {0x10000000, 4 * int64_t(nx)}, {0x20000000, 4 * int64_t(nx)}, {{0, 8}});
    if (s.ok()) stencil = *s;
    else why = s.error().detail;
  }
  struct { Params p; char tail[64]; } params{};
  GwLaunch launch{};
  Stencil stencil;
  std::string why;
};

std::string with(std::string text, const std::string& from, const std::string& to) {
  const size_t at = text.find(from);
  EXPECT_NE(at, text.npos) << from;
  return at == text.npos ? text : text.replace(at, from.size(), to);
}

// ---- formulas ----

struct Formula {
  Stencil s;
  int32_t add(StencilNode n) {
    s.nodes.push_back(n);
    return int32_t(s.nodes.size() - 1);
  }
  int32_t cell(int dx, int dy) {
    StencilNode n;
    n.op = StencilNode::Cell;
    n.dx = int16_t(dx);
    n.dy = int16_t(dy);
    s.radius = std::max({s.radius, std::abs(dx), std::abs(dy)});
    return add(n);
  }
  int32_t constant(float v) {
    StencilNode n;
    std::memcpy(&n.bits, &v, 4);
    return add(n);
  }
  int32_t uniform(uint32_t slot) {
    StencilNode n;
    n.op = StencilNode::Uniform;
    n.slot = slot;
    return add(n);
  }
  int32_t source() {
    StencilNode n;
    n.op = StencilNode::Source;
    n.slot = uint32_t(s.sources.size());
    s.sources.push_back({});
    return add(n);
  }
  int32_t op(StencilNode::Op o, int32_t a, int32_t b = -1, int32_t c = -1, int32_t d = -1, uint8_t predicate = 0) {
    StencilNode n;
    n.op = o;
    n.predicate = predicate;
    n.arg[0] = a, n.arg[1] = b, n.arg[2] = c, n.arg[3] = d;
    return add(n);
  }
};

Stencil random_stencil(std::mt19937& rng, int radius, int sources = 0) {
  Formula f;
  std::vector<int32_t> have;
  const int cells = 1 + int(rng() % 9);
  for (int i = 0; i < cells; i++) have.push_back(f.cell(int(rng() % uint32_t(2 * radius + 1)) - radius, int(rng() % uint32_t(2 * radius + 1)) - radius));
  have.push_back(rng() % 2 ? f.cell(radius, 0) : f.cell(0, -radius));  // the radius is what it is said to be
  int32_t sum = have[0];
  for (size_t i = 1; i < have.size(); i++) {
    const int32_t weight = rng() % 2 ? f.uniform(rng() % 3) : f.constant(0.3f - 0.1f * float(rng() % 7));
    switch (rng() % 5) {
      case 0: sum = f.op(StencilNode::Add, sum, have[i]); break;
      case 1: sum = f.op(StencilNode::Sub, have[i], sum); break;
      case 2: sum = f.op(StencilNode::Fma, weight, have[i], sum); break;
      case 3: sum = f.op(StencilNode::Add, sum, f.op(StencilNode::Mul, weight, have[i])); break;
      case 4: sum = f.op(StencilNode::Select, have[i], sum, f.op(StencilNode::Neg, sum), have[i], 4 /* fcmp olt */); break;
    }
  }
  for (int k = 0; k < sources; k++) {
    const int32_t own = f.source();
    sum = rng() % 2 ? f.op(StencilNode::Add, sum, own) : f.op(StencilNode::Fma, own, sum, own);
  }
  if (rng() % 4 == 0) sum = f.op(StencilNode::Sqrt, f.op(StencilNode::Abs, sum));
  f.op(StencilNode::Mul, sum, f.constant(0.2f));  // keeps values small
  return f.s;
}

// Linear, with coefficients that add up to at most 1.
Stencil random_linear(std::mt19937& rng, int radius) {
  Formula f;
  const int cells = 2 + int(rng() % 8);
  const auto weight = [&] {
    const float w = (0.1f + 0.1f * float(rng() % 9)) / float(cells);
    return rng() % 3 ? f.constant(rng() % 4 ? w : -w) : f.op(StencilNode::Div, f.uniform(rng() % 3), f.constant(float(cells)));
  };
  const auto cell = [&] { return f.cell(int(rng() % uint32_t(2 * radius + 1)) - radius, int(rng() % uint32_t(2 * radius + 1)) - radius); };
  int32_t sum = f.op(StencilNode::Mul, weight(), f.cell(radius, 0));
  for (int i = 1; i < cells; i++) {
    const int32_t c = cell(), w = weight();
    switch (rng() % 4) {
      case 0: sum = f.op(StencilNode::Fma, w, c, sum); break;
      case 1: sum = f.op(StencilNode::Fma, c, w, sum); break;
      case 2: sum = f.op(StencilNode::Add, sum, f.op(StencilNode::Mul, c, w)); break;
      case 3: sum = f.op(StencilNode::Sub, f.op(StencilNode::Mul, w, c), sum); break;
    }
  }
  if (rng() % 2) f.op(StencilNode::Neg, sum);
  return f.s;
}

// The formula for one cell, one rounding per operation. own: the thread's cells of the source arrays.
float evaluate(const Stencil& s, const float* cell, int64_t pitch, const float* uniforms, const float* const* own = nullptr) {
  float v[64];
  size_t count = 0;
  GW_CHECK_INTERNAL(s.nodes.size() <= std::size(v));
  for (const StencilNode& n : s.nodes) {
    const auto x = [&](int k) { return v[n.arg[k]]; };
    volatile float r = 0;                    // no contraction
    switch (n.op) {
      case StencilNode::Cell: r = cell[n.dy * pitch + n.dx]; break;
      case StencilNode::Source: r = *own[n.slot]; break;
      case StencilNode::Uniform: r = uniforms[n.slot]; break;
      case StencilNode::Constant: { float c; std::memcpy(&c, &n.bits, 4); r = c; break; }
      case StencilNode::Add: r = x(0) + x(1); break;
      case StencilNode::Sub: r = x(0) - x(1); break;
      case StencilNode::Mul: r = x(0) * x(1); break;
      case StencilNode::Div: r = x(0) / x(1); break;
      case StencilNode::Neg: r = -x(0); break;
      case StencilNode::Fma: r = std::fma(x(0), x(1), x(2)); break;
      case StencilNode::Abs: r = std::fabs(x(0)); break;
      case StencilNode::Sqrt: r = std::sqrt(x(0)); break;
      case StencilNode::Select: r = x(0) < x(1) ? x(2) : x(3); break;
      default: ADD_FAILURE() << "not in this test";
    }
    v[count++] = r;
  }
  return v[count - 1];
}

struct RowJit {
  explicit RowJit(const Stencil& s) {
    auto ctx = std::make_unique<llvm::LLVMContext>();
    auto m = gwt::parse_ir("", *ctx);        // empty, with the host's layout
    const int functions = timetile::add_row_code(*m, s);
    std::string problems;
    llvm::raw_string_ostream out(problems);
    EXPECT_FALSE(llvm::verifyModule(*m, &out)) << out.str();
    jit.add(std::move(m), std::move(ctx));
    const auto rows = [&](int k) {
      const auto fn = [&](int i) { return jit.fn<timetile::RowFn>(timetile::kRowNames[k + i]); };
      return timetile::RowCode{fn(0), fn(1), fn(2)};
    };
    code.plain = rows(0);
    if (functions == 6) code.lifted = rows(3);
  }
  gwt::MiniJit jit;
  timetile::StencilRows code{};
};

// Two buffers of ny rows of `pitch` floats, starting at an odd place, with random contents everywhere.
struct Buffers {
  Buffers(int ny, int pitch_, std::mt19937& rng) : pitch(pitch_), skip(rng() % 16) {
    std::uniform_real_distribution<float> value(-1, 1);
    for (auto& d : data) {
      d.resize(size_t(ny) * size_t(pitch) + 32);
      for (float& v : d) v = value(rng);
    }
  }
  // Patches of very different magnitude: zeros, denormals and their neighbours, now and then something huge or not finite.
  void scatter_magnitudes(std::mt19937& rng) {
    const bool wild = rng() % 4 == 0;
    for (auto& d : data) {
      for (size_t i = 0; i < d.size();) {
        const size_t end = std::min(d.size(), i + 1 + rng() % 300);
        const int kind = int(rng() % 8), exponent = -int(rng() % 150);
        for (; i < end; i++) d[i] = kind == 0 ? (rng() % 2 ? 0.0f : -0.0f) : std::ldexp(d[i], kind < 3 ? 0 : exponent);
        if (wild && rng() % 16 == 0) d[end - 1] = rng() % 3 == 0 ? INFINITY : std::ldexp(1.0f, 60 + int(rng() % 60));
      }
    }
  }
  float* at(int k) { return data[k].data() + skip; }
  int pitch;
  size_t skip;
  std::vector<float> data[2];
};

// Arrays that the launches only read. Like in a real program, nothing but the cells that the kernel reads can be relied on: the others are signalling NaNs.
struct Sources {
  Sources(const Stencil& s, int nx, int ny, std::mt19937& rng) {
    std::uniform_real_distribution<float> value(-1, 1);
    for (size_t k = 0; k < s.sources.size(); k++) {
      pitch[k] = nx + int(rng() % 9);
      data[k].assign(size_t(ny) * size_t(pitch[k]), std::numeric_limits<float>::signaling_NaN());
      for (int y = s.radius; y < ny - s.radius; y++) for (int x = s.radius; x < nx - s.radius; x++) data[k][size_t(y * pitch[k] + x)] = value(rng);
    }
  }
  std::vector<float> data[timetile::kMaxSources];
  int pitch[timetile::kMaxSources] = {};
};

void launch(const Stencil& s, Buffers& m, int from, int nx, int ny, const float* uniforms, const Sources* sources = nullptr) {
  const float* in = m.at(from);
  float* out = m.at(1 - from);
  for (int y = s.radius; y < ny - s.radius; y++) {
    for (int x = s.radius; x < nx - s.radius; x++) {
      const float* own[timetile::kMaxSources] = {};
      for (size_t k = 0; k < s.sources.size(); k++) own[k] = &sources->data[k][size_t(y * sources->pitch[k] + x)];
      out[int64_t(y) * m.pitch + x] = evaluate(s, in + int64_t(y) * m.pitch + x, m.pitch, uniforms, own);
    }
  }
}

::testing::AssertionResult same(const std::vector<float>& a, const std::vector<float>& b) {
  for (size_t i = 0; i < a.size(); i++) {
    if (std::isnan(a[i]) && std::isnan(b[i])) continue;
    if (std::memcmp(&a[i], &b[i], 4)) return ::testing::AssertionFailure() << "at " << i << ": " << a[i] << " and " << b[i];
  }
  return ::testing::AssertionSuccess();
}

const float kUniforms[3] = {0.25f, -0.125f, 0.4f};

}  // namespace

TEST(ReadStencil, FindsTheFormula) {
  const Read r(kernel(1, kJacobiBody), 1);
  ASSERT_EQ(r.why, "");
  EXPECT_EQ(r.stencil.radius, 1);
  std::vector<std::pair<int, int>> cells;
  int uniforms = 0;
  for (const StencilNode& n : r.stencil.nodes) {
    if (n.op == StencilNode::Cell) cells.push_back({n.dx, n.dy});
    if (n.op != StencilNode::Uniform) continue;
    uniforms++;
    EXPECT_EQ(n.slot, 4u);
  }
  EXPECT_EQ(cells, (std::vector<std::pair<int, int>>{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}));
  EXPECT_EQ(uniforms, 1);
  const StencilNode& last = r.stencil.nodes.back();
  EXPECT_EQ(last.op, StencilNode::Mul);
  // The order of the operands is part of the result only for NaNs, but the order of the additions is not free.
  const float neighbourhood[9] = {0, 3e7f, 0, 1.0f, 0, -3e7f, 0, 1.5f, 0};
  EXPECT_EQ(evaluate(r.stencil, neighbourhood + 4, 3, std::vector<float>{0, 0, 0, 0, 0.5f}.data()), 0.5f * (((1.0f + -3e7f) + 3e7f) + 1.5f));
}

TEST(ReadStencil, UnrollsLoops) {
  const Read r(kernel(2, kLoopBody), 2);
  ASSERT_EQ(r.why, "");
  EXPECT_EQ(r.stencil.radius, 2);
  EXPECT_EQ(std::count_if(r.stencil.nodes.begin(), r.stencil.nodes.end(), [](const StencilNode& n) { return n.op == StencilNode::Cell; }), 5);
  EXPECT_EQ(r.stencil.nodes.back().op, StencilNode::Select);
}

// b = k * (left + right + up + down) - f, where f lies at a fixed address and has rows of its own length.
const std::string kPoissonBody = with(kJacobiBody, "  store float %v, ptr %out, align 4", R"(
  %frow = mul i32 %y, 200
  %fcell = add i32 %frow, %x
  %fcell64 = sext i32 %fcell to i64
  %pf = getelementptr float, ptr inttoptr (i64 805306368 to ptr), i64 %fcell64
  %f = load float, ptr %pf, align 4
  %u = fsub float %v, %f
  store float %u, ptr %out, align 4)");

TEST(ReadStencil, FindsArraysThatAreOnlyRead) {
  const Read r(kernel(1, kPoissonBody), 1);
  ASSERT_EQ(r.why, "");
  ASSERT_EQ(r.stencil.sources.size(), 1u);
  EXPECT_EQ(r.stencil.sources[0], (timetile::Cells{0x30000000, 800}));
  EXPECT_EQ(r.stencil.radius, 1);
  EXPECT_EQ(r.stencil.nodes.back().op, StencilNode::Sub);
}

// The formula is read from one launch, but the pointers change places in the next one. Whatever would then be different has to be refused.
TEST(ReadStencil, RefusesWhatDependsOnTheOrderOfThePointers) {
  const std::string at = "  %row = mul i32 %y, %nx";
  // Which one comes first in memory?
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), at, "  %first = icmp ult i64 %a, %b\n  br i1 %first, label %go, label %done\ngo:\n" + at), 1).why, "");
  // A third array at a distance from one of them would be another one.
  const std::string fixed = "ptr inttoptr (i64 805306368 to ptr)";
  EXPECT_NE(Read(with(with(kernel(1, kPoissonBody), fixed, "ptr %far"), "  %frow = mul", "  %fara = add i64 %a, 536870912\n  %far = inttoptr i64 %fara to ptr\n  %frow = mul"), 1).why, "");
  // Arithmetic with addresses other than adding to them.
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), "%pin = inttoptr i64 %a to ptr", "%low = and i64 %a, 15\n  %at = add i64 %a, %low\n  %pin = inttoptr i64 %at to ptr"), 1).why, "");
}

TEST(ReadStencil, UnderstandsGuardsMadeOfMinimaAndMaxima) {
  // x > 1 && y > 1 && x < nx - 2 && y < ny - 2, as LLVM writes it.
  const auto guard = [](const std::string& limit) {
    return "  %least = call i32 @llvm.smin.i32(i32 %x, i32 %y)\n  %yy = add i32 %y, 32\n  %most = call i32 @llvm.smax.i32(i32 %x, i32 %yy)\n"
           "  %g1 = icmp sgt i32 %least, 1\n  %g2 = icmp slt i32 %most, " + limit + "\n  %g = and i1 %g1, %g2\n  br i1 %g, label %go, label %done\ngo:\n  %row = mul i32 %y, %nx";
  };
  const auto text = [&](const std::string& limit) {
    return with(with(kernel(2, kLoopBody), "  %row = mul i32 %y, %nx", guard(limit)), "[ -2, %body ], [ %d1, %loop ]", "[ -2, %go ], [ %d1, %loop ]") +
           "declare i32 @llvm.smin.i32(i32, i32) #0\ndeclare i32 @llvm.smax.i32(i32, i32) #0\n";
  };
  const auto fixed = [&](const std::string& limit) { return with(text(limit), "[ 0.0, %body ]", "[ 0.0, %go ]"); };
  EXPECT_EQ(Read(fixed("94"), 2).why, "");   // 0 <= x < 94, 32 + y < 94
  EXPECT_NE(Read(fixed("93"), 2).why, "") << "the guard cuts through the box";
}

TEST(ReadStencil, RefusesWhatItCannotFollow) {
  // The guard of the kernel is narrower than the box: some threads of the box do nothing.
  EXPECT_NE(Read(kernel(2, kLoopBody), 1).why, "");
  // An index that depends on the position in another way.
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), "%up = sub i32 %cell, %nx", "%up = sub i32 %cell, %x"), 1).why, "");
  // An index that wraps around inside the box.
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), "%up = sub i32 %cell, %nx", "%up = add i32 %cell, 2147483000"), 1).why, "");
  // Relaxed arithmetic: other code of the kernel may have fused it.
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), "%v = fmul float", "%v = fmul contract float"), 1).why, "");
  // It writes somewhere else.
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), "store float %v, ptr %out", "store float %v, ptr %pe"), 1).why, "");
  // Control flow that depends on data.
  const std::string store = "  store float %v, ptr %out, align 4\n  br label %done";
  EXPECT_NE(Read(with(kernel(1, kJacobiBody), store, "  %q = fcmp olt float %v, 0.0\n  br i1 %q, label %some, label %done\nsome:\n" + store), 1).why, "");
}

TEST(TemporalVectors, SweepBlocksLikeLaunchesOneByOne) {
  if (isa() < Isa::Avx512Base) GTEST_SKIP() << "needs AVX-512";
  std::mt19937 rng(3);
  int lifted = 0;
  for (int formula = 0; formula < 20; formula++) {
    const bool linear = formula % 4 < 2 && formula < 16;
    const Stencil s = linear ? random_linear(rng, 1 + formula % 2) : random_stencil(rng, 1 + formula % 2, formula < 14 ? 0 : 1 + formula / 2 % 2);
    RowJit code(s);
    const bool may_lift = timetile::can_lift(s, kUniforms);
    if (linear) ASSERT_TRUE(may_lift);
    for (int round = 0; round < 25; round++) {
      const int R = s.radius, nx = 2 * R + 1 + int(rng() % (round % 3 ? 40 : 230)), ny = 2 * R + 1 + int(rng() % 90), pairs = 1 + int(rng() % 16);
      Buffers m(ny, nx + int(rng() % 20), rng);
      if (round % 2) m.scatter_magnitudes(rng);
      Buffers want = m;
      const Sources sources(s, nx, ny, rng);
      timetile::TemporalGrid g{};
      g.sources = int(s.sources.size());
      for (int k = 0; k < g.sources; k++) g.source[k] = sources.data[k].data(), g.source_pitch[k] = sources.pitch[k];
      for (int k = 0; k < 2; k++) g.buffer[k] = m.at(k), g.rim[k] = m.at(k);
      g.pitch = m.pitch;
      g.nx = nx, g.ny = ny, g.radius = R;
      g.uniforms = kUniforms;
      g.code = code.code.plain;
      g.stream = rng() % 2;
      if (may_lift) g.lifted = code.code.lifted;
      std::vector<uint8_t> seen(timetile::window_flags(nx, ny)), made;
      timetile::mark_rim(g, seen.data());
      made = seen;
      g.seen = seen.data(), g.made = made.data(), g.look = true;
      // Blocks of any size, in any order.
      const auto cuts = [&](int n) {
        std::vector<int> c{R, n - R};
        while (rng() % 2) c.push_back(R + int(rng() % uint32_t(n - 2 * R)));
        std::sort(c.begin(), c.end());
        c.erase(std::unique(c.begin(), c.end()), c.end());
        return c;
      };
      const std::vector<int> cx = cuts(nx), cy = cuts(ny);
      // Like the first step: one block over everything finds out about the cells.
      const bool one_block = cx.size() == 2 && cy.size() == 2;
      if (!one_block) {
        for (int y = R; y < ny - R; y++) for (int x = R; x < nx - R; x++) {
          const float v = std::fabs(m.at(0)[int64_t(y) * m.pitch + x]);
          seen[size_t(y / timetile::kWindowRows * ((nx + 63) / 64) + x / 64)] |= uint8_t((v != 0 && v < 0x1p-39f ? timetile::kTinyCells : 0) | (v < 0x1p50f ? 0 : timetile::kHugeCells));
        }
        g.look = false;
      }
      for (size_t j = cy.size() - 1; j > 0; j--) {
        for (size_t i = 1; i < cx.size(); i++) {
          std::vector<char> scratch(timetile::block_scratch_bytes(R, g.sources, cy[j] - cy[j - 1], pairs) + 8, 0x7f);
          timetile::sweep_block(g, 0, cx[i - 1], cx[i], cy[j - 1], cy[j], pairs, scratch.data());
          for (size_t k = scratch.size() - 8; k < scratch.size(); k++) ASSERT_EQ(scratch[k], 0x7f) << "beyond the scratch memory";
        }
      }
      // The launches leave their last result in buffer 0; a block leaves it in buffer 1, and does not touch buffer 0.
      const std::vector<float> before = want.data[0], other = want.data[1];
      for (int k = 0; k < 2 * pairs; k++) launch(s, want, k & 1, nx, ny, kUniforms, &sources);
      std::vector<float> expected = other;
      for (int y = R; y < ny - R; y++) std::copy_n(want.at(0) + int64_t(y) * m.pitch + R, nx - 2 * R, expected.data() + m.skip + int64_t(y) * m.pitch + R);
      ASSERT_TRUE(same(m.data[1], expected)) << "formula " << formula << " round " << round << ": " << nx << "x" << ny << ", radius " << R << ", " << pairs << " pairs";
      ASSERT_TRUE(same(m.data[0], before));
      lifted += may_lift && std::any_of(seen.begin(), seen.end(), [](uint8_t f) { return f == timetile::kTinyCells; });
      // What the blocks say about their result is what the next ones rely on.
      std::vector<uint8_t> found(seen.size());
      for (int y = R; y < ny - R; y++) {
        for (int x = R; x < nx - R; x++) {
          const float *v = m.at(1) + int64_t(y) * m.pitch + x, *old = m.at(0) + int64_t(y) * m.pitch + x;
          uint8_t& f = found[size_t(y / timetile::kWindowRows * ((nx + 63) / 64) + x / 64)];
          if (may_lift && !(std::fabs(*v) < 0x1p50f)) f |= timetile::kHugeCells;
          if (std::memcmp(v, old, 4)) f |= timetile::kChangedCells;
        }
      }
      for (size_t w = 0; w < found.size(); w++) {
        ASSERT_EQ(found[w] & ~made[w], 0) << "something went unnoticed";
        ASSERT_EQ(found[w] & timetile::kChangedCells, made[w] & timetile::kChangedCells);
      }
    }
  }
  EXPECT_GT(lifted, 40);
}

TEST(Activity, CoverContainsWhatIsActiveOnce) {
  std::mt19937 rng(9);
  int several = 0;
  for (int round = 0; round < 2000; round++) {
    const timetile::WindowGrid g{1 + int(rng() % 40), 1 + int(rng() % 60)};
    std::vector<uint8_t> flags(g.size(), 0);
    for (uint32_t blobs = rng() % 6; blobs > 0; blobs--) {
      const int x = int(rng() % uint32_t(g.across)), y = int(rng() % uint32_t(g.down)), w = 1 + int(rng() % 12), h = 1 + int(rng() % 20);
      const bool hollow = rng() % 2;
      for (int j = y; j < std::min(g.down, y + h); j++) for (int i = x; i < std::min(g.across, x + w); i++) {
        if (!hollow || j == y || i == x || j == y + h - 1 || i == x + w - 1) flags[size_t(j * g.across + i)] = 1;
      }
    }
    std::vector<timetile::Rect> rects = timetile::cover(g, flags, 1.5, 2.5);
    several += rects.size() > 1;
    for (int pass = 0; pass < 2; pass++) {
      std::vector<int> times(g.size(), 0);
      for (const timetile::Rect& r : rects) {
        ASSERT_TRUE(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= g.across && r.y1 <= g.down && r.area() > 0);
        if (pass == 1) ASSERT_LE(r.y1 - r.y0, 16);
        for (int y = r.y0; y < r.y1; y++) for (int x = r.x0; x < r.x1; x++) times[size_t(y * g.across + x)]++;
      }
      for (size_t i = 0; i < times.size(); i++) {
        ASSERT_LE(times[i], 1);
        if (flags[i]) ASSERT_EQ(times[i], 1) << "round " << round << " pass " << pass;
      }
      timetile::share_out(&rects, 1 + int(rng() % 8), 3, 16, 1.5, 2.5);
    }
  }
  EXPECT_GT(several, 200);
}

TEST(Activity, SpreadReachesNeighbours) {
  const timetile::WindowGrid g{7, 5};
  std::vector<uint8_t> flags(35, timetile::kTinyCells);
  flags[2 * 7 + 3] |= timetile::kChangedCells;
  flags[0] |= timetile::kChangedCells;
  const std::vector<uint8_t> s = timetile::spread(g, flags, timetile::kChangedCells, 2, 1);
  for (int y = 0; y < 5; y++) for (int x = 0; x < 7; x++) {
    EXPECT_EQ(s[size_t(y * 7 + x)] != 0, (std::abs(x - 3) <= 2 && std::abs(y - 2) <= 1) || (x <= 2 && y <= 1)) << x << " " << y;
  }
}

TEST(TemporalVectors, KnowWhenTheyMayLift) {
  Formula mean;                              // (a + b) * k
  mean.op(StencilNode::Mul, mean.op(StencilNode::Add, mean.cell(-1, 0), mean.cell(1, 0)), mean.uniform(0));
  const float half = 0.5f, more = 0.51f, zero = 0;
  EXPECT_TRUE(timetile::can_lift(mean.s, &half));
  EXPECT_FALSE(timetile::can_lift(mean.s, &more)) << "values may grow";
  EXPECT_FALSE(timetile::can_lift(mean.s, &zero)) << "products may vanish";
  Formula square;
  const int32_t c = square.cell(0, 1);
  square.op(StencilNode::Mul, c, c);
  EXPECT_FALSE(timetile::can_lift(square.s, &half));
  Formula shifted;
  shifted.op(StencilNode::Add, shifted.cell(0, 1), shifted.uniform(0));
  EXPECT_FALSE(timetile::can_lift(shifted.s, &half));
}

// Zeros but for a few cells: most of the grid does not change for a long time.
static void quiet(Buffers* m) {
  for (int k = 0; k < 2; k++) {
    std::fill(m->data[k].begin(), m->data[k].end(), 0.0f);
    m->at(k)[20 * m->pitch + 30] = 1;
    m->at(k)[200 * m->pitch + 400] = 1e-30f;
    m->at(k)[150 * m->pitch] = 0.5f;         // on the rim
  }
}

TEST(TemporalVectors, LeaveBothBuffersAsTheLaunchesDo) {
  if (isa() < Isa::Avx512Base) GTEST_SKIP() << "needs AVX-512";
  std::mt19937 rng(4);
  const Stencil s = random_linear(rng, 1);
  RowJit code(s);
  for (uint32_t launches : {12u, 13u, 67u, 198u}) {
    const int nx = 440, ny = 260;
    Buffers m(ny, 450, rng);
    if (launches % 2) m.scatter_magnitudes(rng);
    if (launches > 100) quiet(&m);
    Buffers want = m;
    timetile::PingPong p;
    p.launches = launches;
    for (int k = 0; k < 2; k++) p.buffer[k] = {int64_t(uintptr_t(m.at(k))), 4 * m.pitch};
    p.inside = {{1, 1, 0}, {uint32_t(nx - 1), uint32_t(ny - 1), 1}};
    const uint32_t n = timetile::vector_updates(launches);
    ASSERT_TRUE(n < launches && n + 2 >= launches && n % 2 == 0);
    ASSERT_EQ(rt::reserve_worker_memory(0, 0, timetile::vector_scratch_bytes(p, s)), GW_OK);
    ASSERT_EQ(timetile::run_vector_tiles(p, n, s, code.code, kUniforms, 0x1F80), rt::kNoFault);
    for (uint32_t k = n; k < launches; k++) launch(s, m, int(k & 1), nx, ny, kUniforms);
    for (uint32_t k = 0; k < launches; k++) launch(s, want, int(k & 1), nx, ny, kUniforms);
    ASSERT_TRUE(same(m.data[0], want.data[0])) << launches;
    ASSERT_TRUE(same(m.data[1], want.data[1])) << launches;
  }
}
