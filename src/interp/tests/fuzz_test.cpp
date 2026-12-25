// Random programs: the interpreter and the lowered form must leave the same memory behind.
//
// Programs are well defined by construction: loops are bounded, indices are masked, threads write only what is theirs, and shared memory is read only behind a
// barrier. NaNs are made canonical before they are stored, because their bits are not specified.
// GW_FUZZ_SEED=n runs one program and prints it; GW_FUZZ_COUNT=n runs more of them.
#include <gtest/gtest.h>

#include <cstdlib>
#include <random>

#include "experiment.h"

namespace {

constexpr int kWords = 8, kLongs = 4, kFloats = 5, kDoubles = 3, kShorts = 2, kPredicates = 3;  // registers of each kind
constexpr int kInputWords = 256, kOutputWords = 64;  // per launch, per thread

class Generator {
 public:
  explicit Generator(uint64_t seed) : rng_(seed), ftz_(pick(3)) {}

  std::string program() {
    std::string functions;
    for (int i = 0; i < 2; i++) functions += function(i);
    code_.clear();
    in_function_ = false;
    for (int i = 0; i < 5; i++) {
      block(0, 10);
      phase(i);
    }
    return ".version 8.5\n.target sm_90\n.address_size 64\n.shared .align 8 .b8 exchange[512];\n"
           ".const .align 4 .u32 numbers[8] = {3, 0xffffffff, 17, 0x80000000, 5, 0x7fffffff, 1, 0};\n" + functions +
           ".visible .entry k(.param .u64 in, .param .u64 out, .param .u64 sum) {\n  .local .align 8 .b8 depot[128];\n" + registers() +
           "  .reg .b64 %in, %out, %sum, %own, %a, %b;\n  .reg .b32 %me, %gid, %x, %y;\n"
           "  ld.param.u64 %in, [in];\n  ld.param.u64 %out, [out];\n  ld.param.u64 %sum, [sum];\n  mov.u32 %me, %tid.x;\n  mov.u32 %x, %ctaid.x;\n  mov.u32 %y, %ntid.x;\n"
           "  mad.lo.s32 %gid, %x, %y, %me;\n  mul.wide.u32 %a, %gid, " + std::to_string(4 * kOutputWords) + ";\n  add.s64 %own, %out, %a;\n" + initial_values() + code_ +
           final_stores() + "  ret;\n}\n";
  }

 private:
  uint32_t pick(uint32_t n) { return uint32_t(rng_() % n); }
  template <size_t N> const char* any(const char* const (&list)[N]) { return list[pick(N)]; }
  static std::string number(int64_t v) { return std::to_string(v); }

  std::string word() { return "%r" + number(pick(kWords)); }
  std::string longword() { return "%l" + number(pick(kLongs)); }
  std::string real() { return "%f" + number(pick(kFloats)); }
  std::string wide_real() { return "%d" + number(pick(kDoubles)); }
  std::string half() { return "%h" + number(pick(kShorts)); }
  std::string predicate() { return "%p" + number(pick(kPredicates)); }
  std::string any_word() {
    static constexpr const char* kNumbers[] = {"0", "1", "-1", "7", "31", "32", "255", "0x80000000", "0x7fffffff", "-1000", "0xdeadbeef"};
    return pick(4) ? word() : any(kNumbers);
  }
  std::string any_real() {
    static constexpr const char* kNumbers[] = {"0f3F800000", "0f00000000", "0f80000000", "0fBF000000", "0f00400000", "0f7F7FFFFF", "0f3EAAAAAB", "0f42C80000"};
    return pick(5) ? real() : any(kNumbers);
  }
  // of an f32 instruction: all, none or some of a program flush
  std::string ftz() { return ftz_ == 1 || (ftz_ == 2 && pick(2)) ? ".ftz" : ""; }

  void emit(const std::string& s) { code_ += "  " + s + ";\n"; }
  void emit_guarded(const std::string& s) { emit((pick(6) == 0 ? (pick(2) ? "@" : "@!") + predicate() + " " : "") + s); }
  std::string label() { return "$" + number(++labels_) + (in_function_ ? "f" : "k"); }

  static std::string registers() {
    const auto list = [](const char* type, const char* name, int n) { return std::string("  .reg ") + type + " %" + name + "<" + std::to_string(n) + ">;\n"; };
    return list(".b32", "r", kWords) + list(".b64", "l", kLongs) + list(".f32", "f", kFloats) + list(".f64", "d", kDoubles) + list(".b16", "h", kShorts) +
           list(".pred", "p", kPredicates) + list(".b32", "count", 4) + "  .reg .pred %go;\n  .reg .b32 %t0, %t1, %steps;\n  .reg .b64 %u0, %u1, %q0, %q1, %q2;\n";
  }

  static std::string clear_depot() {
    std::string s;
    for (int i = 0; i < 128; i += 8) s += "  st.local.u64 [depot+" + number(i) + "], 0;\n";
    return s;
  }

  std::string initial_values() {
    std::string s = clear_depot();
    const auto line = [&](const std::string& x) { s += "  " + x + ";\n"; };
    line("and.b32 %x, %gid, 127"), line("mul.wide.u32 %b, %x, 4"), line("add.u64 %b, %b, %in");
    for (int i = 0; i < kWords; i++) line("ld.global.u32 %r" + number(i) + ", [%b+" + number(4 * i) + "]");
    for (int i = 0; i < kLongs; i++) line("ld.global.u32 %x, [%b+" + number(32 + 8 * i) + "]"), line("ld.global.u32 %y, [%b+" + number(36 + 8 * i) + "]"),
                                     line("mov.b64 %l" + number(i) + ", {%x, %y}");
    for (int i = 0; i < kFloats; i++) line("cvt.rn.f32.s32 %f" + number(i) + ", %r" + number(i)), line("mul.f32 %f" + number(i) + ", %f" + number(i) + ", 0f30000000");
    for (int i = 0; i < kDoubles; i++) line("cvt.rn.f64.u32 %d" + number(i) + ", %r" + number(i + 1));
    for (int i = 0; i < kShorts; i++) line("cvt.u16.u32 %h" + number(i) + ", %r" + number(i + 2));
    for (int i = 0; i < kPredicates; i++) line("setp.lt.s32 %p" + number(i) + ", %r" + number(i) + ", %r" + number(i + 1));
    return s;
  }

  std::string final_stores() {
    std::string s;
    int at = 0;
    const auto store = [&](const std::string& type, const std::string& v, int size) {
      at = (at + size - 1) / size * size;
      s += "  st.global." + type + " [%own+" + number(at) + "], " + v + ";\n";
      at += size;
    };
    for (int i = 0; i < kWords; i++) store("u32", "%r" + number(i), 4);
    for (int i = 0; i < kLongs; i++) store("u64", "%l" + number(i), 8);
    for (int i = 0; i < kFloats; i++) {
      const std::string f = "%f" + number(i);
      s += "  testp.notanumber.f32 %go, " + f + ";\n  selp.f32 " + f + ", 0f7FC00000, " + f + ", %go;\n";
      store("f32", f, 4);
    }
    for (int i = 0; i < kDoubles; i++) {
      const std::string d = "%d" + number(i);
      s += "  testp.notanumber.f64 %go, " + d + ";\n  selp.f64 " + d + ", 0d7FF8000000000000, " + d + ", %go;\n";
      store("f64", d, 8);
    }
    for (int i = 0; i < kShorts; i++) store("u16", "%h" + number(i), 2);
    for (int i = 0; i < kPredicates; i++) s += "  selp.b32 %t0, 1, 0, %p" + number(i) + ";\n", store("u32", "%t0", 4);
    EXPECT_LE(at, 4 * kOutputWords / 2);  // the other half belongs to the statements
    return s;
  }

  // A device function (u32, f32) -> u32, computing with registers of its own.
  std::string function(int index) {
    code_.clear();
    in_function_ = true;
    emit("ld.param.b32 %r0, [x]"), emit("ld.param.f32 %f0, [y]");
    block(1, 5);
    emit("st.param.b32 [r], " + word());
    return ".func (.param .b32 r) helper" + number(index) + "(.param .b32 x, .param .b32 y) {\n  .local .align 8 .b8 depot[128];\n" + registers() +
           "  .reg .b64 %a, %b;\n  .reg .b32 %x, %y;\n" + clear_depot() + code_ + "  ret;\n}\n";
  }

  // ---- statements ----

  void block(int depth, int statements) {
    for (int i = 0; i < statements; i++) statement(depth);
  }

  void statement(int depth) {
    switch (pick(depth < 3 ? 17 : 12)) {
      case 0: case 1: case 2: return integer();
      case 3: case 4: return floating();
      case 5: return bits();
      case 6: return comparison();
      case 7: return conversion();
      case 8: return wide_integer();
      case 9: return double_or_short();
      case 10: return private_memory();
      case 11: return in_function_ ? integer() : global_memory();
      case 12: return branch(depth);
      case 13: return loop(depth);
      case 14: return in_function_ ? comparison() : call();
      case 15: return walk();
      default: return table(depth);
    }
  }

  void integer() {
    static constexpr const char* kTwo[] = {"add.u32", "sub.s32", "mul.lo.s32", "mul.hi.u32", "mul.hi.s32", "div.s32", "div.u32", "rem.s32", "rem.u32", "min.s32", "max.u32",
                                           "add.sat.s32", "sub.sat.s32", "mul24.lo.s32", "mul24.hi.u32"};
    static constexpr const char* kThree[] = {"mad.lo.u32", "mad.hi.s32", "sad.s32", "mad24.lo.u32"};
    if (pick(4) == 0) {
      emit_guarded(std::string(any(kThree)) + " " + word() + ", " + any_word() + ", " + any_word() + ", " + any_word());
    } else {
      emit_guarded(std::string(any(kTwo)) + " " + word() + ", " + any_word() + ", " + any_word());
    }
  }

  void bits() {
    static constexpr const char* kTwo[] = {"and.b32", "or.b32", "xor.b32", "shl.b32", "shr.u32", "shr.s32", "bmsk.clamp.b32", "szext.wrap.s32"};
    static constexpr const char* kOne[] = {"not.b32", "popc.b32", "clz.b32", "brev.b32", "bfind.s32", "abs.s32", "neg.s32", "cnot.b32"};
    static constexpr const char* kThree[] = {"bfe.s32", "bfe.u32", "prmt.b32", "shf.l.wrap.b32", "shf.r.clamp.b32"};
    switch (pick(4)) {
      case 0: return emit_guarded(std::string(any(kTwo)) + " " + word() + ", " + any_word() + ", " + any_word());
      case 1: return emit_guarded(std::string(any(kOne)) + " " + word() + ", " + word());
      case 2: return emit_guarded(std::string(any(kThree)) + " " + word() + ", " + any_word() + ", " + any_word() + ", " + any_word());
      default:
        if (pick(2)) return emit("lop3.b32 " + word() + ", " + word() + ", " + word() + ", " + word() + ", " + number(pick(256)));
        return emit("bfi.b32 " + word() + ", " + word() + ", " + word() + ", " + number(pick(40)) + ", " + number(pick(40)));
    }
  }

  void floating() {
    static constexpr const char* kTwo[] = {"add", "sub", "mul", "min", "max", "div.rn", "add.rz", "mul.rp", "sub.rm"};
    static constexpr const char* kOne[] = {"abs", "neg", "sqrt.rn", "rcp.rn", "sqrt.rz"};
    switch (pick(5)) {
      case 0: return emit_guarded("fma.rn" + ftz() + ".f32 " + real() + ", " + any_real() + ", " + any_real() + ", " + any_real());
      case 1: return emit_guarded(std::string(any(kOne)) + ftz() + ".f32 " + real() + ", " + real());
      case 2: return emit_guarded(std::string(any({"add", "mul"})) + ftz() + ".sat.f32 " + real() + ", " + any_real() + ", " + any_real());
      default: return emit_guarded(std::string(any(kTwo)) + ftz() + ".f32 " + real() + ", " + any_real() + ", " + any_real());
    }
  }

  void comparison() {
    static constexpr const char* kIntegers[] = {"eq.s32", "ne.u32", "lt.s32", "le.u32", "gt.s32", "ge.u32"};
    static constexpr const char* kReals[] = {"eq", "ne", "lt", "geu", "nan", "num", "neu"};
    static constexpr const char* kCombine[] = {"and", "or", "xor"};
    switch (pick(6)) {
      case 0: case 1: return emit_guarded(std::string("setp.") + any(kIntegers) + " " + predicate() + ", " + word() + ", " + any_word());
      case 2: return emit(std::string("setp.") + any(kReals) + ftz() + ".f32 " + predicate() + ", " + real() + ", " + any_real());
      case 3: {
        const uint32_t p = pick(kPredicates);
        return emit(std::string("setp.lt.") + any(kCombine) + ".s32 %p" + number(p) + "|%p" + number((p + 1) % kPredicates) + ", " + word() + ", " + word() + ", " +
                    (pick(2) ? "!" : "") + predicate());
      }
      case 4: return emit("selp.b32 " + word() + ", " + any_word() + ", " + any_word() + ", " + predicate());
      default: return emit("selp.f32 " + real() + ", " + any_real() + ", " + any_real() + ", " + predicate());
    }
  }

  void conversion() {
    static constexpr const char* kModes[] = {".rn", ".rz", ".rm", ".rp"};
    static constexpr const char* kIntegral[] = {".rni", ".rzi", ".rmi", ".rpi"};
    switch (pick(8)) {
      case 0: return emit_guarded(std::string("cvt") + any(kModes) + any({".f32.s32 ", ".f32.u32 "}) + real() + ", " + word());
      case 1: return emit_guarded(std::string("cvt") + any(kIntegral) + ftz() + any({".s32.f32 ", ".u32.f32 "}) + word() + ", " + real());
      case 2: return emit(std::string("cvt.rn.f64.") + any({"s64 ", "u64 "}) + wide_real() + ", " + longword());
      case 3: return emit(std::string("cvt") + any(kIntegral) + ".s64.f64 " + longword() + ", " + wide_real());
      case 4: return emit(std::string("cvt") + any(kModes) + ftz() + ".f32.f64 " + real() + ", " + wide_real());
      case 5: return emit("cvt" + ftz() + ".f64.f32 " + wide_real() + ", " + real());
      case 6: return emit(std::string(any({"cvt.s64.s32 ", "cvt.u64.u32 "})) + longword() + ", " + word());
      default: return emit(std::string(any({"cvt.u32.u64 ", "cvt.sat.s32.s64 "})) + word() + ", " + longword());
    }
  }

  void wide_integer() {
    static constexpr const char* kTwo[] = {"add.s64", "sub.u64", "mul.lo.s64", "mul.hi.s64", "mul.hi.u64", "and.b64", "xor.b64", "div.s64", "rem.u64", "min.s64"};
    switch (pick(5)) {
      case 0: return emit(std::string(any({"shl.b64", "shr.s64", "shr.u64"})) + " " + longword() + ", " + longword() + ", " + any_word());
      case 1: return emit(std::string(any({"mul.wide.s32", "mul.wide.u32"})) + " " + longword() + ", " + word() + ", " + any_word());
      case 2:
        emit("add.cc.u32 " + word() + ", " + word() + ", " + word());
        return emit("addc.u32 " + word() + ", " + word() + ", " + word());
      default: return emit_guarded(std::string(any(kTwo)) + " " + longword() + ", " + longword() + ", " + longword());
    }
  }

  void double_or_short() {
    switch (pick(4)) {
      case 0: return emit(std::string(any({"add.f64 ", "mul.f64 ", "sub.f64 ", "min.f64 ", "div.rn.f64 "})) + wide_real() + ", " + wide_real() + ", " + wide_real());
      case 1: return emit("fma.rn.f64 " + wide_real() + ", " + wide_real() + ", " + wide_real() + ", " + wide_real());
      case 2: return emit(std::string(any({"add.s16 ", "mul.lo.u16 ", "sub.s16 ", "min.s16 ", "xor.b16 "})) + half() + ", " + half() + ", " + half());
      default: return emit(std::string(any({"cvt.u32.u16 ", "cvt.s32.s16 ", "cvt.s32.s8 "})) + word() + ", " + half());
    }
  }

  void private_memory() {
    emit("and.b32 %t0, " + word() + ", 31"), emit("mul.wide.u32 %u0, %t0, 4"), emit("mov.u64 %a, depot"), emit("add.u64 %a, %a, %u0");
    // what is read must have been written
    emit("st.local.u32 [%a], " + word());
    if (pick(2)) emit("cvta.local.u64 %b, %a"), emit("ld.u32 " + word() + ", [%b]");
    else if (pick(2)) emit("ld.local.f32 " + real() + ", [%a]");
    else emit("ld.local.s16 " + word() + ", [%a+2]");
  }

  void global_memory() {
    emit("and.b32 %t0, " + word() + ", " + number(kInputWords / 2 - 1)), emit("mul.wide.u32 %u0, %t0, 4");
    switch (pick(5)) {
      case 0: return emit("add.u64 %u0, %u0, %in"), emit("ld.global.u32 " + word() + ", [%u0+16]");
      case 1: return emit("and.b64 %u0, %u0, 28"), emit("mov.u64 %a, numbers"), emit("add.u64 %u0, %u0, %a"), emit("ld.const.u32 " + word() + ", [%u0]");
      case 2: return emit("add.u64 %u0, %in, %u0"), emit("ld.global.v2.u32 {%r1, %r2}, [%u0]");
      case 3: {                      // the second half of the own output
        const std::string at = number(4 * (kOutputWords / 2 + int(pick(16))));
        emit_guarded("st.global.u32 [%own+" + at + "], " + word());
        return emit("ld.global.u32 " + word() + ", [%own+" + at + "]");
      }
      default: return emit("and.b64 %u0, %u0, 28"), emit("add.u64 %u0, %u0, %sum"), emit_guarded("red.global.add.u32 [%u0], " + word());
    }
  }

  // ---- control flow ----

  void branch(int depth) {
    const std::string other = label(), join = label();
    emit(std::string("@") + (pick(2) ? "!" : "") + predicate() + " bra " + other);
    block(depth + 1, 1 + int(pick(3)));
    if (pick(3)) {
      emit("bra " + join);
      code_ += other + ":\n";
      block(depth + 1, 1 + int(pick(3)));
      code_ += join + ":\n";
    } else {
      code_ += other + ":\n";
    }
  }

  void loop(int depth) {
    const std::string start = label(), end = label(), counter = "%count" + number(depth);
    emit("mov.u32 " + counter + ", 0");
    code_ += start + ":\n";
    block(depth + 1, 1 + int(pick(3)));
    if (pick(3) == 0) emit("@" + predicate() + " bra " + end);
    block(depth + 1, 1);
    emit("add.u32 " + counter + ", " + counter + ", 1");
    if (pick(2)) emit("and.b32 %t1, " + word() + ", 7"), emit("setp.lt.u32 %go, " + counter + ", %t1");
    else emit("setp.lt.u32 %go, " + counter + ", " + number(1 + pick(6)));
    emit("@%go bra " + start);
    code_ += end + ":\n";
  }

  void table(int depth) {
    const std::string a = label(), b = label(), c = label(), end = label(), name = "t" + label().substr(1);
    emit("and.b32 %t0, " + word() + ", 3");
    code_ += "  " + name + ": .branchtargets " + a + ", " + b + ", " + a + ", " + c + ";\n";
    emit("brx.idx %t0, " + name);
    for (const std::string& target : {a, b, c}) {
      code_ += target + ":\n";
      block(depth + 1, 1);
      if (pick(4)) emit("bra " + end);  // or fall through
    }
    code_ += end + ":\n";
  }

  // Pointers that move through a loop, trade places and depend on conditions: what address arithmetic is rebuilt from. A pointer starts 24 to 52 bytes
  // into 128; in each of up to 6 iterations it moves by 4 at most twice up and once down.
  void walk() {
    const std::string start = label(), end = label();
    const auto pointer = [&] { return "%q" + number(pick(3)); };
    const auto at = [&](const std::string& p) { return "[" + p + (pick(2) ? "+4" : "") + "]"; };
    emit("mov.u64 %u0, depot"), emit("cvta.local.u64 %u0, %u0");
    emit("add.u64 %q0, %u0, " + number(24 + 4 * pick(4))), emit("add.u64 %q1, %u0, " + number(48 + 4 * pick(2)));
    emit(in_function_ ? "add.u64 %q2, %q0, 8" : "add.u64 %q2, %own, " + number(2 * kOutputWords + 4 * pick(8)));
    emit("mov.u32 %steps, 0");
    code_ += start + ":\n";
    int ups = 0, downs = 0;
    for (int i = 0; i < 6; i++) {
      const std::string p = pointer(), q = pointer();
      switch (pick(8)) {
        case 0: emit_guarded("ld.u32 " + word() + ", " + at(p)); break;
        case 1: emit_guarded("st.u32 " + at(p) + ", " + word()); break;
        case 2: case 3: if (ups++ < 2) emit_guarded("add.s64 " + p + ", " + p + ", 4"); break;
        case 6: if (downs++ < 1) emit_guarded("sub.s64 " + p + ", " + p + ", 4"); break;
        case 4: emit("mov.b64 %u1, " + p), emit("mov.b64 " + p + ", " + q), emit("mov.b64 " + q + ", %u1"); break;
        case 5: emit("selp.b64 " + p + ", " + p + ", " + q + ", " + predicate()); break;
        default:
          if (pick(2)) emit("@" + predicate() + " bra " + end);
          else comparison();
      }
    }
    emit("add.u32 %steps, %steps, 1"), emit("setp.lt.u32 %go, %steps, " + number(1 + pick(6))), emit("@%go bra " + start);
    code_ += end + ":\n";
    emit("ld.u32 " + word() + ", " + at(pointer())), emit("st.u32 " + at(pointer()) + ", " + word());
  }

  void call() {
    emit("{ .param .b32 p; .param .b32 q; .param .b32 s; st.param.b32 [p], " + word() + "; st.param.f32 [q], " + any_real() + "; call.uni (s), helper" + number(pick(2)) +
         ", (p, q); ld.param.b32 " + word() + ", [s]; }");
  }

  // Threads talk to each other between the parts of a program, where all of them are.
  void phase(int index) {
    switch ((index + ftz_) % 4) {
      case 0:
        emit("and.b32 %x, %me, 63"), emit("shl.b32 %x, %x, 3");
        emit("st.shared.u32 [exchange+%x], " + word()), emit("bar.sync 0");
        emit("add.u32 %y, %x, " + number(8 * (1 + pick(5)))), emit("rem.u32 %y, %y, 320"), emit("ld.shared.u32 " + word() + ", [exchange+%y]");
        return emit("bar.sync 0");
      case 1: return emit("bar.red.popc.u32 " + word() + ", 0, " + predicate());
      case 2: return emit("shfl.sync.bfly.b32 " + word() + "|%go, " + word() + ", " + number(1 + pick(7)) + ", 7, -1");
      default: return emit(std::string(any({"redux.sync.add.u32 ", "redux.sync.max.s32 ", "redux.sync.xor.b32 "})) + word() + ", " + word() + ", -1");
    }
  }

  std::mt19937_64 rng_;
  const uint32_t ftz_;
  std::string code_;
  int labels_ = 0;
  bool in_function_ = false;
};

void run(uint64_t seed, bool print) {
  const std::string text = Generator(seed).program();
  if (print) std::printf("%s", text.c_str());
  SCOPED_TRACE("GW_FUZZ_SEED=" + std::to_string(seed));
  gwt::Experiment e(text);
  ASSERT_TRUE(bool(e));
  constexpr uint32_t kGrid = 2, kBlock = 40;  // a full warp and a quarter of one
  std::mt19937_64 rng(seed * 31 + 7);
  std::vector<uint32_t> in(kInputWords);
  for (uint32_t& v : in) {
    v = uint32_t(rng());
    if (rng() % 3 == 0) v %= 64;
    if (rng() % 8 == 0) v = rng() % 2 ? 0x80000000 : 0xffffffff;
  }
  e.compare("k", {kGrid, kBlock}, {gwt::Argument::buffer(in), gwt::Argument::buffer(std::vector<uint32_t>(size_t(kGrid) * kBlock * kOutputWords)),
                                   gwt::Argument::buffer(std::vector<uint32_t>(8))});
}

TEST(Fuzz, InterpreterAgreesWithLoweredCode) {
  if (const char* seed = std::getenv("GW_FUZZ_SEED")) return run(std::strtoull(seed, nullptr, 10), true);
  const char* const count = std::getenv("GW_FUZZ_COUNT");
  const uint64_t n = count ? std::strtoull(count, nullptr, 10) : 100;
  for (uint64_t seed = 1; seed <= n; seed++) {
    run(seed, false);
    if (HasFailure()) break;
  }
}

}  // namespace
