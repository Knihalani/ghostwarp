// Footprints and summaries of kernels whose answers are known by hand: the idioms that the planner and the back ends depend on.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <stdexcept>

#include "analysis/summary.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::analysis;

namespace {

// A kernel in canonical form with parameters %p0, %p1, ...: 'p' pointer (i64), 'i' int, 'u' unsigned, 'l' long, 'f' float. The entry block also defines the ids
// %tx %cx %nx %gx (and y), and then runs into `body`, which ends with a terminator.
struct Kernel {
  llvm::LLVMContext ctx;
  std::unique_ptr<llvm::Module> module;
  KernelInfo info;
  KernelSummary summary;

  Kernel(const std::string& kinds, const std::string& body) {
    std::string ir = "define void @k(ptr noalias readonly %params, ptr noalias %shared) {\nentry:\n";
    info.name = "k";
    uint32_t at = 0;
    for (size_t i = 0; i < kinds.size(); i++) {
      const char c = kinds[i];
      const uint32_t size = c == 'p' || c == 'l' ? 8 : 4;
      const ParamKind kind = c == 'p' ? ParamKind::Pointer : c == 'f' ? ParamKind::Float : c == 'u' ? ParamKind::UInt : ParamKind::Int;
      at = (at + size - 1) / size * size;
      info.params.push_back({at, size, size, kind});
      info.slots.push_back({Slot::Param, kind, uint8_t(size), uint16_t(i), at});
      const std::string n = std::to_string(i), type = c == 'f' ? "float" : size == 8 ? "i64" : "i32";
      ir += "  %q" + n + " = getelementptr i8, ptr %params, i64 " + std::to_string(at) + "\n  %p" + n + " = load " + type + ", ptr %q" + n + ", align " + std::to_string(size) +
            ", !invariant.load !0\n";
      at += size;
    }
    info.param_bytes = at;
    std::string declarations;
    for (const char* axis : {"x", "y"}) {
      const std::string a = axis;
      for (const char* id : {"tid", "ctaid", "ntid"}) {
        const std::string name = "@gw." + std::string(id) + "." + a;
        ir += "  %" + std::string(1, id[0]) + a + " = call i32 " + name + "()\n";
        declarations += "declare i32 " + name + "() #0\n";
      }
      ir += "  %m" + a + " = mul i32 %c" + a + ", %n" + a + "\n  %g" + a + " = add i32 %m" + a + ", %t" + a + "\n";
    }
    ir += body + "}\n" + declarations + "attributes #0 = { nounwind willreturn memory(none) }\n!0 = !{}\n";
    module = gwt::parse_ir(ir, ctx);
    if (!module) throw std::runtime_error("the test's IR does not parse");
    summary = summarise(*module->getFunction("k"), info);
  }
  ConcreteFootprint at(const GwLaunch& launch, FindAllocation find) const {
    ConcreteFootprint f;
    concretise_once(summary.footprint, info, launch, {}, find, &f);
    return f;
  }
  const ConcreteAccess* access(const ConcreteFootprint& f, int slot, Mode mode) const {
    const auto it = std::find_if(f.accesses.begin(), f.accesses.end(), [&](const ConcreteAccess& a) { return a.slot == slot && a.mode == mode; });
    return it == f.accesses.end() ? nullptr : &*it;
  }
};
// Four allocations of 1 MB each, far apart. Nothing is ever read there.
constexpr uint64_t A = 0x100000000000, B = 0x200000000000, C = 0x300000000000, D = 0x400000000000, kMega = 1 << 20;
Range megabytes(uintptr_t p) {
  for (const uint64_t base : {A, B, C, D})
    if (p >= base && p < base + kMega) return {base, base + kMega};
  return {};
}
Range nowhere(uintptr_t) { return {}; }
Range bytes(uint64_t base, uint64_t lo, uint64_t hi) { return {base + lo, base + hi}; }
gwt::Call& shape(gwt::Call& c, uint32_t gx, uint32_t gy, uint32_t bx, uint32_t by) {
  c.launch.grid[0] = gx, c.launch.grid[1] = gy, c.launch.block[0] = bx, c.launch.block[1] = by;
  c.launch.nblocks = uint64_t(gx) * gy, c.launch.threads_per_block = bx * by;
  return c;
}

// address = %base + 4 * index
std::string element(const std::string& name, const std::string& base, const std::string& index) {
  return "  %" + name + "_64 = sext i32 " + index + " to i64\n  %" + name + "_o = shl i64 %" + name + "_64, 2\n  %" + name + "_b = inttoptr i64 " + base + " to ptr\n  %" + name +
         " = getelementptr i8, ptr %" + name + "_b, i64 %" + name + "_o\n";
}

// c[y * n + x] = sum_k a[y * n + k] * b[k * n + x], y = gid.y < n, x = gid.x < n.   (float* c, a, b; int n)
std::string product_body() {
  return "  %inx = icmp slt i32 %gx, %p3\n  %iny = icmp slt i32 %gy, %p3\n  %in = and i1 %inx, %iny\n  br i1 %in, label %head, label %done\n"
         "head:\n  %some = icmp sgt i32 %p3, 0\n  %row = mul i32 %gy, %p3\n  br i1 %some, label %loop, label %store\n"
         "loop:\n  %k = phi i32 [ 0, %head ], [ %k1, %loop ]\n  %s = phi float [ 0.0, %head ], [ %s1, %loop ]\n"
         "  %ia = add i32 %row, %k\n  %kn = mul i32 %k, %p3\n  %ib = add i32 %kn, %gx\n" +
         element("pa", "%p1", "%ia") + element("pb", "%p2", "%ib") +
         "  %av = load float, ptr %pa, align 4\n  %bv = load float, ptr %pb, align 4\n  %ab = fmul float %av, %bv\n  %s1 = fadd float %s, %ab\n"
         "  %k1 = add nsw i32 %k, 1\n  %more = icmp slt i32 %k1, %p3\n  br i1 %more, label %loop, label %store\n"
         "store:\n  %r = phi float [ 0.0, %head ], [ %s1, %loop ]\n  %ic = add i32 %row, %gx\n" +
         element("pc", "%p0", "%ic") + "  store float %r, ptr %pc, align 4\n  br label %done\ndone:\n  ret void\n";
}

}  // namespace

TEST(Cases, MatrixProduct) {
  const Kernel k("pppi", product_body());
  ASSERT_TRUE(k.summary.footprint.known);
  gwt::Call c(1, 1);
  c.with(C, A, B, int32_t(60));
  shape(c, 4, 4, 16, 16);
  const ConcreteFootprint f = k.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_TRUE(f.order_free);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(C, 0, 60 * 60 * 4)}));
  EXPECT_EQ(f.reads, (std::vector<Range>{bytes(A, 0, 60 * 60 * 4), bytes(B, 0, 60 * 60 * 4)}));
  const ConcreteAccess* const a = k.access(f, 1, Mode::Read);
  ASSERT_NE(a, nullptr);
  EXPECT_TRUE(a->affine && a->gid_affine && a->exact);        // a whole row, without gaps
  EXPECT_EQ(a->tid_stride[1], 240);
  EXPECT_EQ(a->tid_stride[0], 0);
  EXPECT_EQ(a->extra_hi - a->extra_lo, 240);
  const ConcreteAccess* const b = k.access(f, 2, Mode::Read);
  ASSERT_NE(b, nullptr);
  EXPECT_TRUE(b->affine);
  EXPECT_FALSE(b->exact);                                     // a column has gaps
  EXPECT_EQ(b->tid_stride[0], 4);

  ASSERT_EQ(k.summary.loops.size(), 1u);
  const LoopFacts& loop = k.summary.loops[0];
  EXPECT_FALSE(loop.varying_trip);
  EXPECT_FALSE(loop.pure);
  EXPECT_FALSE(has_unknown(loop.trips));
  EXPECT_EQ(k.summary.trip_slots, (std::vector<uint16_t>{3}));
  EXPECT_EQ(k.summary.rebasable, (std::vector<uint8_t>{1, 1, 1, 0}));
  EXPECT_EQ(k.summary.order, ThreadOrder::ByLaunch);          // nothing says that c is not a

  // The cost grows with n: four times the threads, twice the rounds.
  const auto plan = bind(k.summary.footprint, k.summary.cost, k.info, {4, 4, 1}, {16, 16, 1}, 0);
  const auto cost = [&](uint64_t n) {
    const uint64_t slots[] = {C, A, B, n};
    return launch_cost(*plan, {slots, {}, {4, 4, 1}});
  };
  EXPECT_GT(cost(64), 1.5 * cost(32));
  EXPECT_LT(cost(64), 10 * cost(32));

  // The output on top of an input.
  gwt::Call overlapping(1, 1);
  overlapping.with(A + 64, A, B, int32_t(60));
  shape(overlapping, 4, 4, 16, 16);
  EXPECT_FALSE(k.at(overlapping.launch, megabytes).order_free);
}

// if (1 <= x < n - 1) b[x] = a[x - 1] + a[x + 1]: the border is not written.
TEST(Cases, StencilInterior) {
  const Kernel k("ppi", "  %lo = icmp sgt i32 %gx, 0\n  %n1 = add nsw i32 %p2, -1\n  %hi = icmp slt i32 %gx, %n1\n  %in = and i1 %lo, %hi\n  br i1 %in, label %body, label %done\n"
                        "body:\n  %il = add i32 %gx, -1\n  %ir = add i32 %gx, 1\n" +
                        element("pl", "%p1", "%il") + element("pr", "%p1", "%ir") + element("po", "%p0", "%gx") +
                        "  %l = load float, ptr %pl, align 4\n  %r = load float, ptr %pr, align 4\n  %s = fadd float %l, %r\n  store float %s, ptr %po, align 4\n  br label %done\n"
                        "done:\n  ret void\n");
  gwt::Call c(8, 16);
  c.with(B, A, int32_t(100));
  const ConcreteFootprint f = k.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(B, 4, 99 * 4)}));
  EXPECT_EQ(f.reads, (std::vector<Range>{bytes(A, 0, 400)}));
  const ConcreteAccess* const w = k.access(f, 0, Mode::Write);
  ASSERT_NE(w, nullptr);
  EXPECT_EQ(w->guard.lo[0], 1u);
  EXPECT_EQ(w->guard.hi[0], 99u);
  EXPECT_TRUE(w->exact);
  EXPECT_TRUE(f.order_free);
  // In place, a thread reads what its neighbours write.
  gwt::Call in_place(8, 16);
  in_place.with(A, A, int32_t(100));
  EXPECT_FALSE(k.at(in_place.launch, megabytes).order_free);
  // Jacobi steps a -> b, b -> a depend on each other; a step on other arrays does not.
  gwt::Call back(8, 16), elsewhere(8, 16);
  back.with(A, B, int32_t(100));
  elsewhere.with(D, C, int32_t(100));
  EXPECT_TRUE(conflict(f, k.at(back.launch, megabytes)));
  EXPECT_FALSE(conflict(f, k.at(elsewhere.launch, megabytes)));
}

// atomicAdd(&h[a[x] & 255], 1): where the updates go depends on the data, but their order does not matter.
TEST(Cases, Histogram) {
  const Kernel k("pp", element("pa", "%p1", "%gx") + "  %v = load i32, ptr %pa, align 4\n  %bin = and i32 %v, 255\n" + element("ph", "%p0", "%bin") +
                       "  %old = atomicrmw add ptr %ph, i32 1 monotonic\n  ret void\n");
  gwt::Call c(4, 64);
  c.with(B, A);
  const ConcreteFootprint f = k.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_TRUE(f.order_free);
  ASSERT_EQ(f.writes.size(), 1u);
  EXPECT_TRUE(f.writes[0].contains(bytes(B, 0, 1024)));
  EXPECT_FALSE(f.writes[0].overlaps(bytes(A, 0, 1024)));
  const ConcreteAccess* const h = k.access(f, 0, Mode::Atomic);
  ASSERT_NE(h, nullptr);
  EXPECT_TRUE(h->commutes);
  EXPECT_FALSE(h->exact);
  EXPECT_FALSE(conflict(f, f));                               // two launches add to the same histogram
  EXPECT_NE(k.summary.order, ThreadOrder::Visible);

  // The old value is used: now the order shows.
  const Kernel ticket("pp", element("ph", "%p0", "0") + "  %old = atomicrmw add ptr %ph, i32 1 monotonic\n" + element("po", "%p1", "%old") + "  store i32 %gx, ptr %po, align 4\n  ret void\n");
  const ConcreteFootprint t = ticket.at(c.launch, megabytes);
  EXPECT_FALSE(t.known && t.order_free);
  EXPECT_EQ(ticket.summary.order, ThreadOrder::Visible);
  EXPECT_TRUE(!t.known || conflict(t, t));
}

// out[a[x]] = x: the index can be any int, so the thread may write anywhere within 8 GB of the pointer.
TEST(Cases, UnboundedScatter) {
  const Kernel k("pp", element("pa", "%p1", "%gx") + "  %v = load i32, ptr %pa, align 4\n" + element("po", "%p0", "%v") + "  store i32 %gx, ptr %po, align 4\n  ret void\n");
  gwt::Call c(4, 64);
  c.with(B, A);
  ConcreteFootprint f = k.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_FALSE(f.order_free);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(B, 0, kMega)}));
  // In no known allocation: the hull stays as large as the index allows.
  f = k.at(c.launch, nowhere);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{{B - (uint64_t(8) << 30), B + (uint64_t(8) << 30)}}));
  // With a 64-bit index there is no limit at all.
  const Kernel wide("pp", element("pa", "%p1", "%gx") + "  %v = load i64, ptr %pa, align 8\n  %o = shl i64 %v, 2\n  %b = inttoptr i64 %p0 to ptr\n  %po = getelementptr i8, ptr %b, i64 %o\n"
                          "  store i32 %gx, ptr %po, align 4\n  ret void\n");
  EXPECT_FALSE(wide.at(c.launch, nowhere).known);
  f = wide.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(B, 0, kMega)}));
}

// if ((unsigned long)(x - 3) < (unsigned long)n) out[x] = 1 with a 64-bit comparison: a negative x - 3 is a huge number, so threads 0 to 2 do not write.
TEST(Cases, UnsignedComparisonOfNegativeNumbers) {
  const std::string store = "  br i1 %in, label %body, label %done\nbody:\n" + element("po", "%p0", "%gx") + "  store i32 1, ptr %po, align 4\n  br label %done\ndone:\n  ret void\n";
  const std::string x = "  %x = sext i32 %gx to i64\n  %d = add i64 %x, -3\n";
  const Kernel below("pl", x + "  %in = icmp ult i64 %d, %p1\n" + store), above("pl", x + "  %in = icmp uge i64 %d, %p1\n" + store);
  gwt::Call c(4, 16);
  c.with(B, int64_t(20));
  const ConcreteFootprint f = below.at(c.launch, megabytes);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(B, 12, 23 * 4)}));
  EXPECT_TRUE(f.accesses[0].exact);
  // Here threads 0 to 2 and 23 to 63 write. A box cannot say that: it covers all and must not claim to be exact.
  const ConcreteFootprint g = above.at(c.launch, megabytes);
  ASSERT_TRUE(g.known);
  EXPECT_EQ(g.writes, (std::vector<Range>{bytes(B, 0, 64 * 4)}));
  EXPECT_FALSE(g.accesses[0].exact);
}

// Only thread 0 of every block writes.
TEST(Cases, OneThreadPerBlock) {
  llvm::LLVMContext ctx;
  const auto m = gwt::parse_ir(gwt::kBlockSumIR, ctx);
  const KernelInfo info = gwt::blocksum_info();
  const KernelSummary s = summarise(*m->getFunction("blocksum"), info);
  gwt::Call c(10, 32);
  c.with(B, A);
  ConcreteFootprint f;
  concretise_once(s.footprint, info, c.launch, {}, megabytes, &f);
  ASSERT_TRUE(f.known);
  EXPECT_EQ(f.writes, (std::vector<Range>{bytes(B, 0, 40)}));
  EXPECT_EQ(f.reads, (std::vector<Range>{bytes(A, 0, 10 * 32 * 4)}));
  EXPECT_TRUE(f.order_free);
  EXPECT_FALSE(s.reads_own_writes);
}

// p[x].first = 1 and p[x].second = 1 for structs of two floats: overlapping ranges, but never a common byte.
TEST(Cases, FieldsOfAStructAreApart) {
  const auto writer = [](int field) {
    return "  %twice = shl i32 %gx, 1\n  %i = add i32 %twice, " + std::to_string(field) + "\n" + element("po", "%p0", "%i") + "  store float 1.0, ptr %po, align 4\n  ret void\n";
  };
  const Kernel first("p", writer(0)), second("p", writer(1));
  gwt::Call c(4, 64);
  c.with(A);
  const ConcreteFootprint f = first.at(c.launch, megabytes), g = second.at(c.launch, megabytes);
  ASSERT_TRUE(f.known && g.known);
  EXPECT_FALSE(conflict(f, g));
  EXPECT_TRUE(conflict(f, f));
  // Shifted by one element the second kernel writes the field of the first.
  gwt::Call shifted(4, 64);
  shifted.with(A + 4);
  EXPECT_TRUE(conflict(f, second.at(shifted.launch, megabytes)));
}

// A pointer that is written to memory, or that depends on data, must not be moved.
TEST(Cases, EscapingPointersAreNotRebasable) {
  const Kernel stored("pp", "  %po = inttoptr i64 %p0 to ptr\n  store i64 %p1, ptr %po, align 8\n  %pb = inttoptr i64 %p1 to ptr\n  store i32 1, ptr %pb, align 4\n  ret void\n");
  EXPECT_EQ(stored.summary.rebasable, (std::vector<uint8_t>{1, 0}));
  const Kernel masked("p", "  %aligned = and i64 %p0, -64\n  %pb = inttoptr i64 %aligned to ptr\n  store i32 1, ptr %pb, align 4\n  ret void\n");
  EXPECT_EQ(masked.summary.rebasable, (std::vector<uint8_t>{0}));
  const Kernel difference("ppp", "  %d = sub i64 %p1, %p0\n  %d32 = trunc i64 %d to i32\n" + element("po", "%p2", "0") + "  store i32 %d32, ptr %po, align 4\n  ret void\n");
  EXPECT_EQ(difference.summary.rebasable, (std::vector<uint8_t>{0, 0, 1}));
  const Kernel chosen("ppi", "  %z = icmp eq i32 %p2, 0\n  %p = select i1 %z, i64 %p0, i64 %p1\n  %pb = inttoptr i64 %p to ptr\n  store i32 1, ptr %pb, align 4\n  ret void\n");
  gwt::Call c(1, 1);
  c.with(A, B, int32_t(1));
  const ConcreteFootprint f = chosen.at(c.launch, megabytes);
  EXPECT_TRUE(!f.known || std::any_of(f.writes.begin(), f.writes.end(), [](Range r) { return r.contains(bytes(B, 0, 4)); }));
}

// while (x) x = next(x): the number of rounds differs from thread to thread.
TEST(Cases, VaryingLoop) {
  const Kernel k("pi", element("pa", "%p0", "%gx") + "  %v = load i32, ptr %pa, align 4\n  br label %loop\nloop:\n  %x = phi i32 [ %v, %entry ], [ %x1, %loop ]\n"
                       "  %x1 = lshr i32 %x, 1\n  %more = icmp ne i32 %x1, 0\n  br i1 %more, label %loop, label %end\nend:\n  store i32 %x, ptr %pa, align 4\n  ret void\n");
  ASSERT_EQ(k.summary.loops.size(), 1u);
  EXPECT_TRUE(k.summary.loops[0].varying_trip);
  EXPECT_TRUE(k.summary.loops[0].pure);
  EXPECT_TRUE(has_unknown(k.summary.loops[0].trips));
  EXPECT_TRUE(k.summary.trip_slots.empty());
  const auto plan = bind(k.summary.footprint, k.summary.cost, k.info, {1, 1, 1}, {64, 1, 1}, 0);
  const uint64_t slots[] = {A, 5};
  EXPECT_TRUE(std::isnan(launch_cost(*plan, {slots, {}, {1, 1, 1}})));
}

// The disk cache may hold anything: truncated and altered records are refused or decoded to something, but never crash.
TEST(Cases, MalformedRecords) {
  const Kernel k("pppi", product_body());
  std::vector<int64_t> good;
  encode(k.summary, &good);
  for (size_t n = 0; n < good.size(); n++) {
    const std::vector<int64_t> part(good.begin(), good.begin() + int64_t(n));
    const int64_t* p = part.data();
    KernelSummary s;
    EXPECT_FALSE(decode(&p, part.data() + n, &s)) << n;
  }
  std::mt19937_64 rng(1);
  for (int round = 0; round < 20000; round++) {
    std::vector<int64_t> bad = good;
    for (int changes = 0; changes < 1 + round % 3; changes++) bad[rng() % bad.size()] = round % 2 ? int64_t(rng() % 40) - 8 : int64_t(rng());
    const int64_t* p = bad.data();
    KernelSummary s;
    if (!decode(&p, bad.data() + bad.size(), &s)) continue;
    // What decodes must be usable.
    const uint64_t slots[] = {C, A, B, 60};
    const auto plan = bind(s.footprint, s.cost, k.info, {4, 4, 1}, {16, 16, 1}, 0);
    ConcreteFootprint f;
    if (plan) concretise(*plan, {slots, {}, {4, 4, 1}}, megabytes, &f);
  }
}
