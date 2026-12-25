// gwref --selftest: small programs whose results, or whose defects, are known. Arithmetic is tested against exact numbers by tests/fuzz/opcodes.py.
#include <cstdio>

#include "numbers.h"
#include "runner.h"

namespace gwref {

namespace {

const std::string kHeader = ".version 6.3\n.target sm_70\n.address_size 64\n";

// Registers and the global thread index in %r0, address of the thread's own word of `out` in %d0.
const std::string kPrologue = R"(
  .reg .pred %p<8>; .reg .b32 %r<16>; .reg .b64 %d<16>; .reg .f32 %f<8>;
  mov.u32 %r1, %tid.x; mov.u32 %r2, %ntid.x; mov.u32 %r3, %ctaid.x;
  mad.lo.s32 %r0, %r3, %r2, %r1;
  ld.param.u64 %d1, [out];
  mul.wide.u32 %d2, %r0, 4;
  add.u64 %d0, %d1, %d2;
)";

std::string kernel(const std::string& body) { return kHeader + ".visible .entry k(.param .u64 out) {" + kPrologue + body + "\n ret;\n}\n"; }

struct Case {
  const char* name;
  std::string ptx;
  std::string spec;
  std::vector<uint32_t> expected;  // the dump
  const char* failure = nullptr;   // or a part of the error message
  const char* printed = "";
};

std::vector<Case> cases() {
  const std::string run8 = "buf o 32 zero 0\narg buf o\nlaunch k 2 1 1 4 1 1\n";
  const std::string run32 = "buf o 128 zero 0\narg buf o\nlaunch k 1 1 1 32 1 1\n";
  std::vector<Case> all;

  all.push_back({"thread ids", kernel("st.global.u32 [%d0], %r0;"), run8, {0, 1, 2, 3, 4, 5, 6, 7}});

  // Each thread writes its shared cell, then reads its neighbour's.
  all.push_back({"barrier and shared memory", kernel(R"(
    .shared .align 4 .b8 cell[16];
    mov.u32 %r4, cell; shl.b32 %r5, %r1, 2; add.u32 %r6, %r4, %r5;
    st.shared.u32 [%r6], %r0;
    bar.sync 0;
    add.u32 %r7, %r1, 1; and.b32 %r7, %r7, 3; shl.b32 %r7, %r7, 2; add.u32 %r6, %r4, %r7;
    ld.shared.u32 %r8, [%r6]; st.global.u32 [%d0], %r8;)"), run8, {1, 2, 3, 0, 5, 6, 7, 4}});

  all.push_back({"missing barrier is a race", kernel(R"(
    ld.global.u32 %r4, [%d1]; add.u32 %r4, %r4, 1; st.global.u32 [%d1], %r4;)"), run8, {}, "race"});

  all.push_back({"equal values are not a race", kernel("mov.b32 %r4, 7; st.global.u32 [%d1], %r4;"), run8, {7, 0, 0, 0, 0, 0, 0, 0}});

  all.push_back({"atomics are not a race", kernel("atom.global.add.u32 %r4, [%d1], %r0;"), run8, {28, 0, 0, 0, 0, 0, 0, 0}});

  all.push_back({"out of bounds", kernel("st.global.u32 [%d0+32], %r0;"), run8, {}, "outside every allocation"});
  all.push_back({"end pointer", kernel("st.global.u32 [%d1+-4], %r2;"), "buf o 32 zero 0\narg buf o 32\nlaunch k 1 1 1 1 1 1\n", {0, 0, 0, 0, 0, 0, 0, 1}});
  all.push_back({"misaligned", kernel("st.global.u32 [%d0+2], %r0;"), run8, {}, "misaligned"});
  all.push_back({"unknown instruction", kernel("frobnicate.u32 %r1, %r2;"), run8, {}, "unsupported instruction"});
  all.push_back({"unknown modifier", kernel("add.fast.u32 %r1, %r2, %r3;"), run8, {}, "unknown modifier"});

  all.push_back({"deadlock", kernel(R"(
    setp.eq.u32 %p1, %r1, 0; @%p1 bra L1; bar.sync 0; bra L2; L1: shfl.sync.up.b32 %r4|%p2, %r1, 1, 31, 3; L2:)"), run8, {}, "deadlock"});

  // Lane i asks for lane i+3 inside segments of 8 lanes; at the end of a segment it keeps its own value.
  {
    Case c{"shuffle with segments", kernel(R"(
      shfl.sync.down.b32 %r4|%p1, %r1, 3, 6175, -1;
      mov.b32 %r5, 100; @!%p1 add.u32 %r4, %r4, %r5; st.global.u32 [%d0], %r4;)"), run32, {}};
    for (uint32_t lane = 0; lane < 32; ++lane) c.expected.push_back(lane % 8 < 5 ? lane + 3 : lane + 100);
    all.push_back(c);
  }
  // For .up the clamp is the lowest lane that may be read: lane i asks for lane i-3, but not below lane 2 of its segment of 8.
  {
    Case c{"shuffle up with a clamp", kernel(R"(
      shfl.sync.up.b32 %r4|%p1, %r1, 3, 6146, -1;
      mov.b32 %r5, 100; @!%p1 add.u32 %r4, %r4, %r5; st.global.u32 [%d0], %r4;)"), run32, {}};
    for (uint32_t lane = 0; lane < 32; ++lane) c.expected.push_back(lane % 8 >= 5 ? lane - 3 : lane + 100);
    all.push_back(c);
  }
  all.push_back({"ballot without returned lanes", kernel(R"(
    setp.gt.u32 %p1, %r1, 2; @%p1 ret;
    setp.ne.u32 %p2, %r1, 1; vote.sync.ballot.b32 %r4, %p2, -1; st.global.u32 [%d0], %r4;)"), run8, {5, 5, 5, 0, 5, 5, 5, 0}});
  all.push_back({"shuffle from a returned lane", kernel(R"(
    setp.eq.u32 %p1, %r1, 3; @%p1 ret; shfl.sync.down.b32 %r4, %r1, 1, 31, -1; st.global.u32 [%d0], %r4;)"), run8, {}, "does not take part"});

  all.push_back({"parameters in registers", kHeader + ".func (.reg .u32 result) f(.reg .u32 a, .reg .u32 b) { mul.lo.u32 result, a, b; ret; }\n.visible .entry k(.param .u64 out) {" +
                 kPrologue + "call (%r4), f, (%r0, 5); add.u32 %r4, %r4, %r0; st.global.u32 [%d0], %r4; ret; }", run8, {0, 6, 12, 18, 24, 30, 36, 42}});

  // Lanes of one block increment a counter inside a spin lock; blocks run together.
  all.push_back({"spin lock", kernel(R"(
    L1: atom.global.cas.b32 %r4, [%d1], 0, 1; setp.ne.s32 %p1, %r4, 0; @%p1 bra L1;
    ld.global.u32 %r5, [%d1+4]; add.u32 %r5, %r5, 1; st.global.u32 [%d1+4], %r5;
    atom.global.exch.b32 %r4, [%d1], 0;)"), "buf o 8 zero 0\narg buf o\nlaunch k 4 1 1 64 1 1\n", {0, 256}});

  // printf with mixed argument sizes, one line per thread.
  all.push_back({"printf", kHeader + R"(
    .extern .func (.param .b32 r) vprintf (.param .b64 a, .param .b64 b);
    .global .align 1 .b8 text[17] = {37, 100, 32, 37, 46, 50, 102, 32, 37, 108, 108, 120, 32, 37, 37, 10, 0};
    .visible .entry k(.param .u64 out) {
      .local .align 8 .b8 args[24];
      .reg .b32 %r<4>; .reg .b64 %d<8>; .reg .b64 %SP;
      mov.u32 %r1, %tid.x; mov.b64 %d1, args; cvta.local.u64 %SP, %d1;
      st.u32 [%SP], %r1; mov.b64 %d2, 0d3FF8000000000000; st.u64 [%SP+8], %d2; mov.b64 %d3, 81985529216486895; st.u64 [%SP+16], %d3;
      mov.b64 %d4, text; cvta.global.u64 %d5, %d4;
      { .param .b64 param0; st.param.b64 [param0], %d5; .param .b64 param1; st.param.b64 [param1], %SP; .param .b32 retval0;
        call.uni (retval0), vprintf, (param0, param1); ld.param.b32 %r2, [retval0]; }
      ret;
    })", "buf o 4 zero 0\narg buf o\nlaunch k 1 1 1 2 1 1\n", {0}, nullptr, "0 1.50 123456789abcdef %\n1 1.50 123456789abcdef %\n"});

  // A virtual call: the function is read from a table in global memory. The callee uses private memory of its own.
  all.push_back({"indirect call", kHeader + R"(
    .func (.param .b32 r) twice (.param .b32 x);
    .func (.param .b32 r) square (.param .b32 x) {
      .local .align 4 .b8 depot[4]; .reg .b32 %r<3>; .reg .b64 %SPL;
      mov.b64 %SPL, depot; ld.param.b32 %r1, [x]; st.local.b32 [%SPL], %r1; ld.local.b32 %r2, [%SPL]; mul.lo.s32 %r2, %r2, %r1; st.param.b32 [r], %r2; ret;
    }
    .global .align 8 .u64 table[2] = {twice, square};
    .visible .entry k(.param .u64 out) {)" + kPrologue + R"(
      and.b32 %r4, %r0, 1; mul.wide.u32 %d3, %r4, 8; mov.b64 %d4, table; add.u64 %d4, %d4, %d3; ld.global.u64 %d5, [%d4];
      { .param .b32 param0; st.param.b32 [param0], %r0; .param .b32 retval0;
        proto : .callprototype (.param .b32 _) _ (.param .b32 _);
        call (retval0), %d5, (param0), proto; ld.param.b32 %r5, [retval0]; }
      st.global.u32 [%d0], %r5; ret;
    }
    .func (.param .b32 r) twice (.param .b32 x) { .reg .b32 %r<2>; ld.param.b32 %r1, [x]; add.u32 %r1, %r1, %r1; st.param.b32 [r], %r1; ret; })",
                 run8, {0, 1, 4, 9, 8, 25, 12, 49}});

  // A struct parameter, a __constant__ variable that is rewritten between launches, and its final value in the dump.
  all.push_back({"struct, constant, host write", kHeader + R"(
    .const .align 4 .u32 scale = 3;
    .visible .entry k(.param .align 8 .b8 s[24]) {
      .reg .b32 %r<8>; .reg .b64 %d<8>;
      ld.param.u64 %d1, [s+8]; ld.param.u32 %r1, [s]; ld.param.u32 %r2, [s+16]; ld.const.u32 %r3, [scale]; ld.global.u32 %r4, [%d1];
      mad.lo.s32 %r4, %r4, %r3, %r1; add.u32 %r4, %r4, %r2; st.global.u32 [%d1], %r4; ret;
    })", "buf o 8 zero 0 managed\nhostwrite o 4 02000000\narg struct u32:10 buf:o:4 u32:100\nlaunch k 1 1 1 1 1 1\nglobal scale 0 05000000\n"
         "arg struct u32:1 buf:o:4 u32:2\nlaunch k 1 1 1 1 1 1\ndumpglobal scale\n", {0, (2 * 3 + 110) * 5 + 3, 5}});

  all.push_back({"dynamic shared memory", kHeader + R"(
    .extern .shared .align 4 .b8 dynamic[];
    .shared .align 4 .b8 fixed[20];
    .visible .entry k(.param .u64 out) {)" + kPrologue + R"(
      shl.b32 %r4, %r1, 2; mov.u32 %r5, dynamic; add.u32 %r5, %r5, %r4; st.shared.u32 [%r5], %r0; st.shared.u32 [fixed+16], %r2; bar.sync 0;
      xor.b32 %r4, %r4, 12; mov.u32 %r5, dynamic; add.u32 %r5, %r5, %r4; ld.shared.u32 %r6, [%r5]; ld.shared.u32 %r7, [fixed+16];
      mad.lo.s32 %r6, %r7, 10, %r6; st.global.u32 [%d0], %r6; ret;
    })", "buf o 32 zero 0\narg buf o\nshared 16\nlaunch k 2 1 1 4 1 1\n", {43, 42, 41, 40, 47, 46, 45, 44}});

  // Names may be reused in inner scopes; labels in different scopes do not collide.
  all.push_back({"scopes", kernel(R"(
    mov.b32 %r4, 1; { .reg .b32 %r<5>; mov.b32 %r4, 5; bra L; L: } { bra L; mov.b32 %r4, 9; L: } st.global.u32 [%d0], %r4;)"), run8, {1, 1, 1, 1, 1, 1, 1, 1}});

  all.push_back({"branch table", kernel(R"(
    and.b32 %r4, %r1, 3; mov.b32 %r5, 0;
    T: .branchtargets A, B, A, C;
    brx.idx %r4, T;
    A: mov.b32 %r5, 10; bra E; B: mov.b32 %r5, 20; bra E; C: mov.b32 %r5, 30; E: st.global.u32 [%d0], %r5;)"), run8, {10, 20, 10, 30, 10, 20, 10, 30}});

  all.push_back({"assertion of trap", kernel("trap;"), run8, {}, "trap"});
  all.push_back({"copy and free", kernel("st.global.u32 [%d0], %r0;"),
                 "buf o 16 zero 0\nbuf q 16 iota 0\narg buf o\nlaunch k 1 1 1 4 1 1\ncopy q 4 o 8 8\nfree o\n", {0, 2, 3, 3}});
  return all;
}

int run_case(const Case& c, const Options& options) {
  std::string failure;
  RunResult r;
  try {
    Module m = Module::parse(c.ptx);
    r = run_spec(m, gwspec::parse(c.spec), options);
    if (!r.stats.races.empty()) failure = r.stats.races[0];
  } catch (const std::exception& e) {
    failure = e.what();
  }
  if (c.failure) {
    if (failure.find(c.failure) != std::string::npos) return 0;
    std::printf("selftest %s: expected an error with '%s', got '%s'\n", c.name, c.failure, failure.c_str());
    return 1;
  }
  if (!failure.empty()) {
    std::printf("selftest %s: %s\n", c.name, failure.c_str());
    return 1;
  }
  std::vector<uint32_t> got(r.dump.size() / 4);
  std::memcpy(got.data(), r.dump.data(), got.size() * 4);
  int bad = 0;
  if (got.size() != c.expected.size()) {
    std::printf("selftest %s: dump has %zu words, expected %zu\n", c.name, got.size(), c.expected.size());
    return 1;
  }
  for (size_t i = 0; i < got.size(); ++i)
    if (got[i] != c.expected[i] && !bad++) std::printf("selftest %s: word %zu is %u, expected %u\n", c.name, i, got[i], c.expected[i]);
  if (r.printed != c.printed) std::printf("selftest %s: printed '%s', expected '%s'\n", c.name, r.printed.c_str(), c.printed), ++bad;
  return bad != 0;
}

}  // namespace

int selftest() {
  int bad = 0, runs = 0;
  for (const Case& c : cases()) {
    const std::string name = c.name;
    for (unsigned quantum : {1u, 3u, 1u << 16}) {
      for (unsigned resident : {1u, 3u}) {
        for (Options::Order order : {Options::Order::Forward, Options::Order::Reverse, Options::Order::Random}) {
          if (name == "printf" && (order != Options::Order::Forward || quantum < 1000)) continue;  // lines come in any order
          Options o;
          o.order = order;
          o.quantum = quantum;
          o.resident_blocks = resident;
          o.detect_races = name != "spin lock";  // the detector does not know locks
          bad += run_case(c, o);
          ++runs;
        }
      }
    }
  }
  std::printf("gwref selftest: %d runs, %d failed\n", runs, bad);
  return bad ? 1 : 0;
}

}  // namespace gwref
