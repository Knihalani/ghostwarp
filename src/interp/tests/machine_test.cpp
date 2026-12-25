// Calls, barriers, warp operations, scheduling and failures.
#include <gtest/gtest.h>

#include <bit>
#include <numeric>

#include "experiment.h"

namespace {

using gwt::Argument;
using gwt::Experiment;
using gwt::Launch;
using Words = std::vector<uint32_t>;

const std::string kHeader = ".version 8.5\n.target sm_90\n.address_size 64\n";

// A kernel k(u32* out, const u32* in) whose body finds: %i = linear id in the launch (1-D), %out and %in = addresses of its own elements.
std::string body(const std::string& regs, const std::string& code) {
  return ".visible .entry k(.param .u64 out, .param .u64 in) {\n  .reg .b64 %out, %in, %at;\n  .reg .b32 %i, %a, %b;\n" + regs +
         "  ld.param.u64 %out, [out];\n  ld.param.u64 %in, [in];\n  mov.u32 %a, %ctaid.x;\n  mov.u32 %b, %ntid.x;\n  mul.lo.u32 %i, %a, %b;\n"
         "  mov.u32 %a, %tid.x;\n  add.u32 %i, %i, %a;\n  mul.wide.u32 %at, %i, 4;\n  add.u64 %out, %out, %at;\n  add.u64 %in, %in, %at;\n" + code + "  ret;\n}\n";
}

Words numbers(uint32_t n, uint32_t factor = 2654435761u) {
  Words r(n);
  for (uint32_t i = 0; i < n; i++) r[i] = i * factor;
  return r;
}

// Runs k in both machines and returns the output.
Words run(const std::string& text, uint32_t grid, uint32_t block, const Words& in, uint32_t dynamic_shared = 0) {
  Experiment e(kHeader + text);
  if (!e) return {};
  return e.compare("k", {grid, block, dynamic_shared}, {Argument::buffer(Words(grid * block)), Argument::buffer(in)}).read<uint32_t>(0);
}

// ---- barriers and shared memory ----

TEST(Machine, BarrierPassesSharedMemoryOn) {
  const Words in = numbers(4 * 48);
  const Words out = run(".shared .align 4 .b8 box[192];\n" +
      body("  .reg .b32 %v, %t, %s;\n",
           "  ld.global.u32 %v, [%in];\n  mov.u32 %t, %tid.x;\n  shl.b32 %s, %t, 2;\n  st.shared.u32 [box+%s], %v;\n"
           "  bar.sync 0;\n  add.u32 %t, %t, 1;\n  rem.u32 %t, %t, 48;\n  shl.b32 %s, %t, 2;\n  ld.shared.u32 %v, [box+%s];\n"
           "  bar.sync 0;\n  st.global.u32 [%out], %v;\n"), 4, 48, in);
  ASSERT_EQ(out.size(), in.size());
  for (uint32_t i = 0; i < out.size(); i++) EXPECT_EQ(out[i], in[i / 48 * 48 + (i + 1) % 48]) << i;
}

TEST(Machine, DynamicSharedMemoryStartsBehindTheStaticOne) {
  const Words out = run(".shared .align 4 .b8 fixed[20];\n.extern .shared .align 8 .b8 dyn[];\n" +
      body("  .reg .b32 %d, %f, %n;\n  .reg .b64 %g;\n",
           "  mov.u32 %d, dyn;\n  mov.u32 %f, fixed;\n  sub.u32 %d, %d, %f;\n  mov.u32 %n, %dynamic_smem_size;\n  shl.b32 %n, %n, 16;\n  or.b32 %d, %d, %n;\n"
           "  st.global.u32 [%out], %d;\n"), 1, 2, numbers(2), 256);
  EXPECT_EQ(out, Words(2, 256u << 16 | 32));
}

TEST(Machine, BarrierReductions) {
  const Words in = {1, 0, 7, 0, 5, 5, 5, 5};
  const Words out = run(body("  .reg .b32 %v, %n, %r;\n  .reg .pred %p, %all, %any;\n",
                             "  ld.global.u32 %v, [%in];\n  setp.ne.u32 %p, %v, 0;\n  bar.red.popc.u32 %n, 0, %p;\n  bar.red.and.pred %all, 0, %p;\n"
                             "  barrier.cta.red.or.pred %any, 0, !%p;\n  shl.b32 %r, %n, 8;\n  selp.b32 %a, 16, 0, %all;\n  selp.b32 %b, 1, 0, %any;\n"
                             "  or.b32 %r, %r, %a;\n  or.b32 %r, %r, %b;\n  st.global.u32 [%out], %r;\n"), 2, 4, in);
  EXPECT_EQ(out, (Words{0x201, 0x201, 0x201, 0x201, 0x410, 0x410, 0x410, 0x410}));
}

TEST(Machine, FinishedThreadsDoNotHoldUpABarrier) {
  const Words out = run(body("  .reg .pred %p;\n  .reg .b32 %v;\n",
                             "  mov.u32 %v, %tid.x;\n  setp.gt.u32 %p, %v, 2;\n  st.global.u32 [%out], 9;\n  @%p ret;\n  bar.sync 0;\n  st.global.u32 [%out], %v;\n"),
                        1, 5, numbers(5));
  EXPECT_EQ(out, (Words{0, 1, 2, 9, 9}));
}

// ---- video instructions ----

// Worked out by hand from the manual: both machines share the decoding of selectors.
TEST(Machine, VideoInstructions) {
  const struct { const char* text; uint32_t a, b, c, result; } cases[] = {
      {"vadd.s32.u32.s32.sat D, A.b0, B.h1", 0x12345680, 0xfffe0000, 0, 126},
      {"vsub.s32.s32.s32.sat D, A, B", 0x80000000, 1, 0, 0x80000000},
      {"vsub.u32.u32.u32.sat D, A, B", 1, 2, 0, 0},
      {"vabsdiff.s32.s32.s32.sat D.h0, A.b0, B.b2, C", 0x80, 0x7f0000, 0xaabbccdd, 0xaabb00ff},
      {"vadd.s32.s32.s32.sat D.b1, A.b0, B.b2, C", 0x7f, 0x7f0000, 0xaabbccdd, 0xaabb7fdd},
      {"vmin.s32.s32.s32.sat.add D, A, B, C", uint32_t(-5), 3, 10, 5},
      {"vmax.u32.u32.u32.min D, A, B, C", 7, 9, 8, 8},
      {"vshl.s32.u32.u32.clamp D, A, B", 1, 40, 0, 0},
      {"vshl.s32.u32.u32.wrap D, A, B", 1, 40, 0, 0x100},
      {"vshr.s32.s32.u32.clamp D, A, B", 0x80000000, 99, 0, ~0u},
      {"vshr.u32.u32.u32.clamp D, A, B", 0x80000000, 32, 0, 0},
      {"vmad.s32.s32.u32.sat D, A, B, -C", 0x7fffffff, 2, 1, 0x7fffffff},
      {"vmad.u32.u32.u32.shr15 D, A.h0, B.h0, C", 0x12348000, 0xffff8000, 0x8000, 0x8001},
      {"vmad.u32.u32.u32.po D, A, B, C", 3, 4, 5, 18},
      {"vmad.s32.u32.u32 D, -A, B, C", 3, 4, 5, uint32_t(-7)},
      {"vmad.s32.s32.s32.shr7 D, A, -B, C", 100, 3, 0, uint32_t(-3)},
      {"vset.s32.u32.lt D, A, B.b3", ~0u, 0xff000000, 0, 1},
      {"vset.u32.u32.ge.add D, A, B, C", 5, 5, 41, 42},
      {"vset.s32.s32.ne D.h1, A, B, C", 5, 6, 0xaabbccdd, 0x0001ccdd},
      {"vadd2.s32.s32.u32.sat D, A, B, C", 0x7fff8000, 0x0001ffff, 0, 0x7fff7fff},
      {"vsub2.s32.s32.s32.sat D.h0, A.h10, B.h32, C", 0x00010005, 3, 0xaabbccdd, 0xaabb0002},
      {"vmin2.s32.u32.u32.add D.h10, A.h00, B.h22, C", 7, 5, 100, 110},
      {"vavrg2.s32.s32.s32 D, A, B, C", 0x0003fffd, 0x00020000, 0, 0x0003fffe},
      {"vadd4.u32.u32.u32.sat D, A, B, C", 0xff010203, 0x01020304, 0, 0xff030507},
      {"vabsdiff4.u32.u32.u32.add D, A, B, C", 0x01020304, 0x04030201, 10, 18},
      {"vmax4.s32.s32.s32 D.b31, A.b0123, B.b7654, C", 0x0102f304, 0x05060708, 0xaabbccdd, 0x05bb07dd},
      {"vset4.s32.s32.gt D, A, B, C", 0x01ff0000, 1, 0, 0x01000000},
  };
  std::string code;
  Words expected;
  for (const auto& c : cases) {
    std::string line = c.text;
    for (const auto& [letter, name] : {std::pair('A', "%x"), {'B', "%y"}, {'C', "%z"}, {'D', "%d"}}) {
      if (const size_t at = line.find(letter); at != line.npos) line.replace(at, 1, name);
    }
    code += "  mov.b32 %x, " + std::to_string(c.a) + ";\n  mov.b32 %y, " + std::to_string(c.b) + ";\n  mov.b32 %z, " + std::to_string(c.c) + ";\n  " + line +
            ";\n  st.global.u32 [%out+" + std::to_string(4 * expected.size()) + "], %d;\n";
    expected.push_back(c.result);
  }
  Experiment e(kHeader + body("  .reg .b32 %x, %y, %z, %d;\n", code));
  ASSERT_TRUE(bool(e));
  const Words out = e.compare("k", {1, 1}, {Argument::buffer(Words(expected.size())), Argument::buffer(Words(1))}).read<uint32_t>(0);
  for (size_t i = 0; i < expected.size(); i++) EXPECT_EQ(out[i], expected[i]) << cases[i].text;
}

// ---- warp operations ----

// Shuffles of a warp of 32 and a rest of 8, all modes, against the pseudo code of the manual, and with a segment mask as used for cube-shaped exchange.
TEST(Machine, ShuffleModes) {
  const uint32_t n = 40;
  const Words in = numbers(n);
  for (const char* const mode : {"up", "down", "bfly", "idx"}) {
    for (const auto& [b, c] : std::vector<std::pair<uint32_t, uint32_t>>{{1, 31}, {5, 31}, {1, 0}, {3, 0x1807}, {2, 0x1f00 | 31}, {37, 31}, {4, 0x1003}}) {
      const Words out = run(body("  .reg .b32 %v, %r;\n  .reg .pred %p;\n",
                                 "  ld.global.u32 %v, [%in];\n  shfl.sync." + std::string(mode) + ".b32 %r|%p, %v, " + std::to_string(b) + ", " + std::to_string(c) +
                                     ", -1;\n  selp.b32 %r, %r, 0, %p;\n  st.global.u32 [%out], %r;\n"), 1, n, in);
      ASSERT_EQ(out.size(), n);
      for (uint32_t t = 0; t < n; t++) {
        const uint32_t lane = t % 32, living = t < 32 ? 32 : 8, segment = c >> 8 & 31, clamp = c & 31, bval = b & 31;
        const int high = int((lane & segment) | (clamp & ~segment)), low = int(lane & segment);
        const std::string m = mode;
        const int j = m == "up" ? int(lane) - int(bval) : m == "down" ? int(lane + bval) : m == "bfly" ? int(lane ^ bval) : low | int(bval & ~segment);
        const bool valid = m == "up" ? j >= high : j <= high;
        if (valid && uint32_t(j) >= living) continue;  // the source does not exist: undefined
        EXPECT_EQ(out[t], valid ? in[t / 32 * 32 + uint32_t(j)] : 0) << mode << " " << b << " " << c << " thread " << t;
      }
    }
  }
}

TEST(Machine, VotesMatchesAndReductions) {
  Words in(64);
  for (uint32_t i = 0; i < 64; i++) in[i] = i < 32 ? i % 5 : 3;
  const Words ballot = run(body("  .reg .b32 %v, %r;\n  .reg .pred %p;\n",
                                "  ld.global.u32 %v, [%in];\n  setp.eq.u32 %p, %v, 3;\n  vote.sync.ballot.b32 %r, %p, -1;\n  st.global.u32 [%out], %r;\n"), 1, 64, in);
  uint32_t threes = 0;
  for (uint32_t i = 0; i < 32; i++) threes |= uint32_t(i % 5 == 3) << i;
  EXPECT_EQ(ballot[7], threes);
  EXPECT_EQ(ballot[40], ~0u);

  const Words votes = run(body("  .reg .b32 %v, %r, %s;\n  .reg .pred %p, %q;\n",
                               "  ld.global.u32 %v, [%in];\n  setp.eq.u32 %p, %v, 3;\n  vote.sync.all.pred %q, %p, -1;\n  selp.b32 %r, 1, 0, %q;\n"
                               "  vote.sync.any.pred %q, %p, -1;\n  selp.b32 %s, 2, 0, %q;\n  or.b32 %r, %r, %s;\n"
                               "  vote.sync.uni.pred %q, %p, -1;\n  selp.b32 %s, 4, 0, %q;\n  or.b32 %r, %r, %s;\n  st.global.u32 [%out], %r;\n"), 1, 64, in);
  EXPECT_EQ(votes[0], 2u);
  EXPECT_EQ(votes[63], 7u);

  const Words any = run(body("  .reg .b32 %v, %r;\n", "  ld.global.u32 %v, [%in];\n  match.sync.any.b32 %r, %v, -1;\n  st.global.u32 [%out], %r;\n"), 1, 64, in);
  EXPECT_EQ(any[8], threes);
  const Words all = run(body("  .reg .b32 %v, %r, %s;\n  .reg .pred %p;\n",
                             "  ld.global.u32 %v, [%in];\n  match.sync.all.b32 %r|%p, %v, -1;\n  selp.b32 %s, 1, 0, %p;\n  xor.b32 %r, %r, %s;\n  st.global.u32 [%out], %r;\n"),
                        1, 64, in);
  EXPECT_EQ(all[8], 0u);
  EXPECT_EQ(all[33], ~1u);

  for (const auto& [op, first, second] : std::vector<std::tuple<std::string, uint32_t, uint32_t>>{
           {"add.u32", 61, 96}, {"max.s32", 4, 3}, {"min.u32", 0, 3}, {"or.b32", 7, 3}, {"and.b32", 0, 3}, {"xor.b32", 4, 0}}) {
    const Words r = run(body("  .reg .b32 %v, %r;\n", "  ld.global.u32 %v, [%in];\n  redux.sync." + op + " %r, %v, -1;\n  st.global.u32 [%out], %r;\n"), 1, 64, in);
    uint32_t expected = 0;
    if (op == "xor.b32") for (uint32_t i = 0; i < 32; i++) expected ^= in[i];
    EXPECT_EQ(r[1], op == "xor.b32" ? expected : first) << op;
    EXPECT_EQ(r[62], second) << op;
  }
}

// Members only: the odd lanes sum among themselves while the even ones do something else.
TEST(Machine, MemberMasksInDivergedCode) {
  const Words in = numbers(32, 1);
  const Words out = run(body("  .reg .b32 %v, %r, %t;\n  .reg .pred %odd;\n",
                             "  ld.global.u32 %v, [%in];\n  and.b32 %t, %v, 1;\n  setp.ne.u32 %odd, %t, 0;\n  @%odd bra $odd;\n"
                             "  redux.sync.max.u32 %r, %v, 0x55555555;\n  bra $done;\n$odd:\n  redux.sync.add.u32 %r, %v, 0xaaaaaaaa;\n"
                             "$done:\n  bar.warp.sync 0xffffffff;\n  st.global.u32 [%out], %r;\n"), 1, 32, in);
  for (uint32_t i = 0; i < 32; i++) EXPECT_EQ(out[i], i & 1 ? 256u : 30u) << i;
}

// The old forms have no mask: whoever is there takes part. Lanes 0-9 vote in one arm, the others in the other arm, then all together.
TEST(Machine, UnsynchronisedFormsUseTheActiveLanes) {
  Experiment e(kHeader + body("  .reg .b32 %t, %r, %s;\n  .reg .pred %p, %true;\n",
      "  mov.u32 %t, %laneid;\n  setp.lt.u32 %p, %t, 10;\n  setp.eq.u32 %true, 0, 0;\n  @%p bra $low;\n"
      "  vote.ballot.b32 %r, %true;\n  bra $join;\n$low:\n  activemask.b32 %r;\n$join:\n  vote.ballot.b32 %s, %true;\n  popc.b32 %s, %s;\n"
      "  xor.b32 %r, %r, %s;\n  st.global.u32 [%out], %r;\n"));
  ASSERT_TRUE(bool(e));
  const auto r = e.interpret("k", {1, 32}, {Argument::buffer(Words(32)), Argument::buffer(Words(32))});
  EXPECT_EQ(r.error, "");
  const Words out = r.read<uint32_t>(0);
  for (uint32_t i = 0; i < 32; i++) EXPECT_EQ(out[i], (i < 10 ? 0x3ffu : ~0x3ffu) ^ 32) << i;
}

// ---- calls ----

// They also wait for a lane that computes for longer than its turn lasts.
TEST(Machine, UnsynchronisedFormsWaitForSlowLanes) {
  const Words out = run(body("  .reg .b32 %n, %r;\n  .reg .pred %p, %true;\n",
                             "  mov.u32 %n, %tid.x;\n  mul.lo.u32 %n, %n, 200;\n$loop:\n  sub.s32 %n, %n, 1;\n  setp.gt.s32 %p, %n, 0;\n  @%p bra $loop;\n"
                             "  setp.eq.u32 %true, 0, 0;\n  vote.ballot.b32 %r, %true;\n  st.global.u32 [%out], %r;\n"), 1, 32, numbers(32));
  EXPECT_EQ(out, Words(32, ~0u));
}

TEST(Machine, FunctionsParametersAndResults) {
  const Words in = numbers(20, 1);
  const Words out = run(
      ".func (.param .b32 r) twice(.param .b32 x) {\n  .reg .b32 %a;\n  ld.param.b32 %a, [x];\n  add.u32 %a, %a, %a;\n  st.param.b32 [r], %a;\n  ret;\n}\n"
      ".func (.param .align 4 .b8 r[12]) three(.param .align 4 .b8 s[8]) {\n  .reg .b32 %a, %b;\n  ld.param.b32 %a, [s];\n  ld.param.b32 %b, [s+4];\n"
      "  st.param.b32 [r+8], %a;\n  st.param.b32 [r+4], %b;\n  add.u32 %a, %a, %b;\n  st.param.b32 [r], %a;\n  ret;\n}\n"
      ".func (.reg .b32 %r) old(.reg .b32 %x, .reg .b32 %y) {\n  sub.u32 %r, %x, %y;\n  ret;\n}\n" +
      body("  .reg .b32 %v, %w;\n",
           "  ld.global.u32 %v, [%in];\n"
           "  { .param .b32 p; .param .b32 q; st.param.b32 [p], %v; call.uni (q), twice, (p); ld.param.b32 %w, [q]; }\n"
           "  { .param .align 4 .b8 p[8]; .param .align 4 .b8 q[12]; st.param.b32 [p], %w; st.param.b32 [p+4], 1000; call (q), three, (p);\n"
           "    ld.param.b32 %a, [q]; ld.param.b32 %b, [q+8]; ld.param.b32 %w, [q+4]; }\n"
           "  mad.lo.u32 %a, %a, %b, %w;\n  call (%w), old, (%a, 7);\n  st.global.u32 [%out], %w;\n"), 1, 20, in);
  for (uint32_t i = 0; i < 20; i++) EXPECT_EQ(out[i], (2 * i + 1000) * 2 * i + 1000 - 7) << i;
}

TEST(Machine, Recursion) {
  const Words in = numbers(12, 1);
  const Words out = run(
      ".func (.param .b32 r) fib(.param .b32 n);\n"
      ".func (.param .b32 r) fib(.param .b32 n) {\n  .reg .b32 %n, %a, %b;\n  .reg .pred %p;\n  ld.param.b32 %n, [n];\n  setp.lt.u32 %p, %n, 2;\n  @%p bra $leaf;\n"
      "  sub.u32 %a, %n, 1;\n  { .param .b32 x; .param .b32 y; st.param.b32 [x], %a; call (y), fib, (x); ld.param.b32 %a, [y]; }\n"
      "  sub.u32 %b, %n, 2;\n  { .param .b32 x; .param .b32 y; st.param.b32 [x], %b; call (y), fib, (x); ld.param.b32 %b, [y]; }\n"
      "  add.u32 %n, %a, %b;\n$leaf:\n  st.param.b32 [r], %n;\n  ret;\n}\n" +
      body("  .reg .b32 %v;\n", "  ld.global.u32 %v, [%in];\n  { .param .b32 p; .param .b32 q; st.param.b32 [p], %v; call (q), fib, (p); ld.param.b32 %v, [q]; }\n"
                                "  st.global.u32 [%out], %v;\n"), 1, 12, in);
  EXPECT_EQ(out, (Words{0, 1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89}));
}

// A C++ virtual call: one kernel writes an object with a pointer to its table, another one calls through it. The pointer is a value in memory that has to mean
// the same in both kernels, in both machines, and across launches.
TEST(Machine, VirtualCallOnAnObjectBuiltByAnotherKernel) {
  const std::string text = kHeader +
      ".func (.param .b32 r) circle(.param .b64 self) {\n  .reg .b64 %s;\n  .reg .b32 %v;\n  ld.param.b64 %s, [self];\n  ld.global.u32 %v, [%s+8];\n  mul.lo.u32 %v, %v, 3;\n"
      "  st.param.b32 [r], %v;\n  ret;\n}\n"
      ".func (.param .b32 r) square(.param .b64 self) {\n  .reg .b64 %s;\n  .reg .b32 %v;\n  ld.param.b64 %s, [self];\n  ld.global.u32 %v, [%s+8];\n  mul.lo.u32 %v, %v, %v;\n"
      "  st.param.b32 [r], %v;\n  ret;\n}\n"
      ".global .align 8 .u64 circle_table[2] = {0, circle};\n.global .align 8 .u64 square_table[2] = {0, square};\n"
      ".visible .entry build(.param .u64 objects) {\n  .reg .b64 %o, %at, %t, %u;\n  .reg .b32 %i, %k;\n  .reg .pred %p;\n  ld.param.u64 %o, [objects];\n"
      "  mov.u32 %i, %tid.x;\n  mul.wide.u32 %at, %i, 16;\n  add.u64 %o, %o, %at;\n  and.b32 %k, %i, 1;\n  setp.eq.u32 %p, %k, 0;\n"
      "  mov.u64 %t, circle_table+8;\n  mov.u64 %u, square_table+8;\n  selp.b64 %t, %t, %u, %p;\n  st.global.u64 [%o], %t;\n  st.global.u32 [%o+8], %i;\n  ret;\n}\n"
      ".visible .entry area(.param .u64 objects, .param .u64 out) {\n  .reg .b64 %o, %at, %t, %q, %f;\n  .reg .b32 %i, %r;\n  ld.param.u64 %o, [objects];\n  ld.param.u64 %q, [out];\n"
      "  mov.u32 %i, %tid.x;\n  mul.wide.u32 %at, %i, 16;\n  add.u64 %o, %o, %at;\n  mul.wide.u32 %at, %i, 4;\n  add.u64 %q, %q, %at;\n"
      "  ld.global.u64 %t, [%o];\n  ld.global.u64 %f, [%t];\n"
      "  { .param .b64 p; .param .b32 r; st.param.b64 [p], %o;\n    proto : .callprototype (.param .b32 _) _ (.param .b64 _);\n    call (r), %f, (p), proto;\n    ld.param.b32 %r, [r]; }\n"
      "  st.global.u32 [%q], %r;\n  ret;\n}\n";
  // The object holds the address of a table, so both launches have to share the storage of the tables: with the tables copied to a buffer.
  Experiment e(text);
  ASSERT_TRUE(bool(e));
  const uint64_t circle = e.source().function_token("circle"), square = e.source().function_token("square");
  ASSERT_NE(circle, square);
  for (const auto& g : e.source().globals()) {
    ASSERT_EQ(g.relocs.size(), 1u);
    EXPECT_TRUE(g.relocs[0].is_function);
    EXPECT_EQ(g.relocs[0].offset, 8u);
  }
  const auto built = e.interpret("build", {1, 16}, {Argument::buffer(std::vector<uint64_t>(32))});
  ASSERT_EQ(built.error, "");
  // Replace the addresses of the first run's tables by those of tables that live here.
  static const uint64_t tables[2] = {circle, square};
  std::vector<uint64_t> objects = built.read<uint64_t>(0);
  ASSERT_NE(objects[0], objects[2]);
  for (uint32_t i = 0; i < 16; i++) objects[2 * i] = uint64_t(&tables[i & 1]);
  const Words out = e.compare("area", {1, 16}, {Argument::buffer(objects), Argument::buffer(Words(16))}).read<uint32_t>(1);
  for (uint32_t i = 0; i < 16; i++) EXPECT_EQ(out[i], i & 1 ? i * i : 3 * i) << i;

  objects[4] = uint64_t(&objects[5]);  // not a function
  const auto wild = e.interpret("area", {1, 16}, {Argument::buffer(objects), Argument::buffer(Words(16))});
  EXPECT_EQ(wild.code, GW_ERROR_LAUNCH_FAILURE) << wild.error;
  EXPECT_NE(wild.error.find("thread: [2,0,0]"), std::string::npos) << wild.error;
}

// A swap that succeeds, one that fails because of the upper half, and an exchange.
TEST(Machine, AtomicsOf128Bits) {
  Experiment e(kHeader + ".shared .align 16 .b8 cell[16];\n" +
      body("  .reg .b64 %x, %y;\n  .reg .b128 %first, %second, %old;\n",
           "  mov.b128 %first, {1, 2};\n  mov.b128 %second, {1, 3};\n  st.shared.b128 [cell], %first;\n"
           "  atom.shared.cas.b128 %old, [cell], %first, %second;\n  mov.b128 {%x, %y}, %old;\n  st.global.u32 [%out], %y;\n"
           "  atom.shared.cas.b128 %old, [cell], %first, %first;\n  mov.b128 {%x, %y}, %old;\n  st.global.u32 [%out+4], %y;\n"
           "  atom.shared.exch.b128 %old, [cell], %first;\n  mov.b128 {%x, %y}, %old;\n  st.global.u32 [%out+8], %y;\n"
           "  ld.shared.b128 %old, [cell];\n  mov.b128 {%x, %y}, %old;\n  st.global.u32 [%out+12], %y;\n"));
  ASSERT_TRUE(bool(e));
  EXPECT_EQ(e.compare("k", {1, 1}, {Argument::buffer(Words(4)), Argument::buffer(Words(1))}).read<uint32_t>(0), (Words{2, 3, 3, 2}));
}

TEST(Machine, PrivateMemoryAndAlloca) {
  const Words in = numbers(40, 7);
  const Words out = run(body("  .local .align 8 .b8 depot[64];\n  .reg .b64 %sp, %p, %q, %n, %save;\n  .reg .b32 %v, %k, %sum;\n  .reg .pred %c, %isl;\n",
      "  ld.global.u32 %v, [%in];\n  mov.u64 %sp, depot;\n  cvta.local.u64 %p, %sp;\n  mov.u32 %k, 0;\n$fill:\n  mul.wide.u32 %n, %k, 4;\n  add.u64 %q, %p, %n;\n"
      "  add.u32 %sum, %v, %k;\n  st.u32 [%q], %sum;\n  add.u32 %k, %k, 1;\n  setp.lt.u32 %c, %k, 16;\n  @%c bra $fill;\n"
      "  isspacep.local %isl, %p;\n  stacksave.u64 %save;\n  mov.u64 %n, 32;\n  alloca.u64 %q, %n, 16;\n  st.local.u32 [%q+28], %v;\n  and.b32 %k, %v, 15;\n"
      "  mul.wide.u32 %n, %k, 4;\n  add.u64 %n, %p, %n;\n  ld.u32 %sum, [%n];\n  ld.local.u32 %k, [%q+28];\n  stackrestore.u64 %save;\n  add.u32 %sum, %sum, %k;\n"
      "  selp.b32 %sum, %sum, 0, %isl;\n  st.global.u32 [%out], %sum;\n"), 2, 20, in);
  for (uint32_t i = 0; i < 40; i++) EXPECT_EQ(out[i], 2 * in[i] + (in[i] & 15)) << i;
}

TEST(Machine, BranchTables) {
  const Words in = {0, 1, 2, 3, 2, 1, 0, 3};
  const Words out = run(body("  .reg .b32 %v;\n",
      "  ld.global.u32 %v, [%in];\n  t : .branchtargets $a, $b, $c, $b;\n  brx.idx.uni %v, t;\n$a:\n  mov.u32 %v, 10;\n  bra $end;\n$b:\n  mov.u32 %v, 20;\n  bra $end;\n"
      "$c:\n  mov.u32 %v, 30;\n$end:\n  st.global.u32 [%out], %v;\n"), 1, 8, in);
  EXPECT_EQ(out, (Words{10, 20, 30, 20, 30, 20, 10, 20}));
}

// ---- threads that wait for each other ----

// Every thread takes a lock, in a block where one OS thread runs them all: whoever spins has to let the owner go on.
TEST(Machine, SpinLock) {
  Experiment e(kHeader + ".visible .entry k(.param .u64 lock, .param .u64 count) {\n  .reg .b64 %l, %c;\n  .reg .b32 %o, %v, %n;\n  .reg .pred %p;\n  ld.param.u64 %l, [lock];\n"
      "  ld.param.u64 %c, [count];\n  mov.u32 %n, 0;\n$spin:\n  atom.global.cas.b32 %o, [%l], 0, 1;\n  setp.ne.u32 %p, %o, 0;\n  @%p bra $spin;\n  ld.global.u32 %v, [%c];\n"
      // hold the lock for longer than a slice
      "$work:\n  add.u32 %n, %n, 1;\n  setp.lt.u32 %p, %n, 1500;\n  @%p bra $work;\n"
      "  add.u32 %v, %v, 1;\n  st.global.u32 [%c], %v;\n  atom.global.exch.b32 %o, [%l], 0;\n  ret;\n}\n");
  ASSERT_TRUE(bool(e));
  const auto r = e.interpret("k", {3, 40}, {Argument::buffer(Words{0}), Argument::buffer(Words{0})});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.read<uint32_t>(1), Words{120});
}

// Thread 0 waits for a flag that the last thread sets.
TEST(Machine, FlagInSharedMemory) {
  Experiment e(kHeader + ".shared .align 4 .u32 flag;\n" + body("  .reg .b32 %t, %v;\n  .reg .pred %p;\n",
      "  mov.u32 %t, %tid.x;\n  setp.eq.u32 %p, %t, 0;\n  @%p st.shared.u32 [flag], 0;\n  bar.sync 0;\n  setp.eq.u32 %p, %t, 39;\n  @%p st.shared.u32 [flag], 77;\n"
      "$wait:\n  ld.volatile.shared.u32 %v, [flag];\n  setp.eq.u32 %p, %v, 0;\n  @%p bra $wait;\n  st.global.u32 [%out], %v;\n"));
  ASSERT_TRUE(bool(e));
  const auto r = e.interpret("k", {2, 40}, {Argument::buffer(Words(80)), Argument::buffer(Words(80))});
  EXPECT_EQ(r.error, "");
  EXPECT_EQ(r.read<uint32_t>(0), Words(80, 77));
}

// ---- failures ----

TEST(Machine, ReportsWhatFailed) {
  const auto failing = [](const std::string& text, uint32_t threads = 4) {
    Experiment e(kHeader + text);
    return e.interpret("k", {2, threads}, {Argument::buffer(Words(2 * threads)), Argument::buffer(Words(2 * threads))});
  };
  auto r = failing(body("  .reg .pred %p;\n", "  setp.eq.u32 %p, %i, 6;\n  @%p trap;\n"));
  EXPECT_EQ(r.code, GW_ERROR_LAUNCH_FAILURE);
  EXPECT_NE(r.error.find("trap"), std::string::npos) << r.error;
  EXPECT_NE(r.error.find("block: [1,0,0], thread: [2,0,0]"), std::string::npos) << r.error;

  // Lanes that wait for members which have gone to the barrier.
  r = failing(body("  .reg .pred %p;\n  .reg .b32 %t;\n", "  mov.u32 %t, %tid.x;\n  setp.eq.u32 %p, %t, 0;\n  @%p bar.warp.sync 15;\n  bar.sync 0;\n"));
  EXPECT_EQ(r.code, GW_ERROR_LAUNCH_FAILURE);
  EXPECT_NE(r.error.find("wait for each other"), std::string::npos) << r.error;

  r = failing(".func dive() {\n  .local .b8 big[4096];\n  .reg .b64 %a;\n  mov.u64 %a, big;\n  st.local.u64 [%a], %a;\n  call dive;\n  ret;\n}\n" + body("", "  call dive;\n"));
  EXPECT_EQ(r.code, GW_ERROR_LAUNCH_FAILURE);
  EXPECT_NE(r.error.find("stack overflow"), std::string::npos) << r.error;

  r = failing(".extern .func missing();\n" + body("", "  call missing;\n"));
  EXPECT_EQ(r.code, GW_ERROR_NOT_SUPPORTED);
  EXPECT_NE(r.error.find("missing"), std::string::npos) << r.error;

  r = failing(body("  .reg .b32 %v;\n", "  tex.2d.v4.f32.s32 {%a, %b, %v, %i}, [tex, {%a, %b}];\n"));
  EXPECT_EQ(r.code, GW_ERROR_NOT_SUPPORTED);
  EXPECT_NE(r.error.find("tex.2d"), std::string::npos) << r.error;
}

TEST(Machine, AssertionsNameTheThread) {
  Experiment e(kHeader +
      ".extern .func __assertfail(.param .b64 m, .param .b64 f, .param .b32 l, .param .b64 n, .param .b64 c);\n"
      ".global .align 1 .b8 msg[6] = {120, 32, 62, 32, 48, 0};\n.global .align 1 .b8 file[5] = {97, 46, 99, 117, 0};\n.global .align 1 .b8 fn[3] = {102, 110, 0};\n" +
      body("  .reg .b64 %m;\n  .reg .pred %p;\n",
           "  setp.ne.u32 %p, %i, 5;\n  @%p bra $ok;\n  { .param .b64 a; .param .b64 b; .param .b32 c; .param .b64 d; .param .b64 e;\n    mov.u64 %m, msg; st.param.b64 [a], %m;\n"
           "    mov.u64 %m, file; st.param.b64 [b], %m;\n    st.param.b32 [c], 42;\n    mov.u64 %m, fn; st.param.b64 [d], %m;\n    st.param.b64 [e], 1;\n"
           "    call.uni __assertfail, (a, b, c, d, e); }\n$ok:\n"));
  ASSERT_TRUE(bool(e));
  const auto r = e.interpret("k", {2, 4}, {Argument::buffer(Words(8)), Argument::buffer(Words(8))});
  EXPECT_EQ(r.code, GW_ERROR_ASSERT);
  EXPECT_EQ(r.error, "a.cu:42: fn: block: [1,0,0], thread: [1,0,0] Assertion `x > 0` failed.");
}

}  // namespace
