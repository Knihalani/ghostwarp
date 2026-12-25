// Every opcode with every type and qualifier, interpreter against lowered code: all pairs of special values, then random ones.
#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <functional>
#include <random>

#include "experiment.h"

namespace {

using gwt::Argument;
using Values = std::vector<uint64_t>;

constexpr uint32_t kThreads = 1024;
constexpr int kMaxSources = 5;

struct Operation {
  // "add.u32 D, A, B": capital letters stand for registers, E for the fourth source, F for the fifth, Q for a second result, M for the address of global memory
  // that belongs to the thread and the operation.
  std::string text;
  std::string dest;                  // type: "u32", "pred", ...
  std::vector<std::string> sources;
};

int bits_of(const std::string& type) {
  if (type == "pred") return 1;
  if (type == "bf16") return 16;
  if (type.ends_with("x2")) return 2 * std::stoi(type.substr(type.find_first_of("0123456789")));
  return std::stoi(type.substr(type.find_first_of("0123456789")));
}
bool is_float(const std::string& t) { return t[0] == 'f' || t.starts_with("bf"); }

// ---- inputs ----

const Values& special_values(const std::string& type) {
  static const Values f16 = {0, 0x8000, 1, 0x8001, 0x3ff, 0x83ff, 0x400, 0x8400, 0x3c00, 0xbc00, 0x3800, 0x3e00, 0x4100, 0x7bff, 0xfbff, 0x7c00, 0xfc00, 0x7e00, 0x3c01};
  static const Values bf16 = {0, 0x8000, 1, 0x807f, 0x7f, 0x80, 0x8080, 0x3f80, 0xbf80, 0x3f00, 0x3fc0, 0x4020, 0x7f7f, 0xff7f, 0x7f80, 0xff80, 0x7fc0, 0x3f81};
  static const Values f32 = {0, 0x80000000, 1, 0x80000001, 0x7fffff, 0x807fffff, 0x800000, 0x80800000, 0x3f800000, 0xbf800000, 0x3f000000, 0xbf000000, 0x3fc00000,
                             0x40200000, 0xc0200000, 0x4b7fffff, 0x4f000000, 0xcf000000, 0x4f800000, 0x5f000000, 0x5f800000, 0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000,
                             0x7fc00000, 0x33800000, 0x38800000, 0x477fe000, 0x477ff000};
  static const Values f64 = {0, 0x8000000000000000, 1, 0x000fffffffffffff, 0x0010000000000000, 0x3ff0000000000000, 0xbff0000000000000, 0x3fe0000000000000,
                             0x3ff8000000000000, 0x4004000000000000, 0xc004000000000000, 0x41dfffffffc00000, 0x41e0000000000000, 0xc1e0000000000000, 0x41f0000000000000,
                             0x43e0000000000000, 0xc3e0000000000000, 0x43f0000000000000, 0x7fefffffffffffff, 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000,
                             0x47efffffe0000000, 0x47effffff0000000, 0x36a0000000000000, 0x3690000000000000, 0x380fffffffffffff};
  static const Values ints = {0, 1, 2, 3, 5, 7, 8, 15, 16, 17, 31, 32, 33, 63, 64, 65, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000,
                              0xffffffff, 0x100000000, 0x7fffffffffffffff, 0x8000000000000000, ~0ull, ~0ull - 1};
  static const Values pred = {0, 1};
  return type == "f16" ? f16 : type == "bf16" ? bf16 : type == "f32" ? f32 : type == "f64" ? f64 : type == "pred" ? pred : ints;
}

uint64_t random_value(const std::string& type, std::mt19937_64& rng) {
  uint64_t r = rng();
  if (type == "f32" && r % 3) return std::bit_cast<uint32_t>(std::ldexp(float(int32_t(rng())), int(rng() % 40) - 46));  // of moderate size, so that results are finite
  if (type == "f64" && r % 3) return std::bit_cast<uint64_t>(std::ldexp(double(int64_t(rng())), int(rng() % 80) - 100));
  if (!is_float(type) && r % 4 == 0) return rng() % 80;                                // small: shift amounts, positions, widths
  return r;
}

uint64_t input_value(const std::string& type, uint32_t thread, int operand, std::mt19937_64& rng) {
  if (type.ends_with("x2")) {
    const std::string half = type.substr(0, type.size() - 2);
    const int width = bits_of(half);
    const uint64_t mask = (1ull << width) - 1;
    return (input_value(half, thread, operand, rng) & mask) | (input_value(half, thread * 7 + 3, operand, rng) & mask) << width;
  }
  const Values& s = special_values(type);
  const size_t n = s.size();
  if (operand == 0 && thread < 900) return s[thread % n];
  if (operand == 1 && thread < 900) return s[thread / n % n];
  if (operand == 2 && thread < 900) return s[(thread * 11 + thread / n) % n];
  return thread % 3 == 0 ? s[rng() % n] : random_value(type, rng);
}

// ---- one kernel for a batch of operations ----

std::string declared(const std::string& type) { return type == "pred" ? ".pred" : ".b" + std::to_string(std::max(bits_of(type), 16)); }

std::string kernel_text(const std::vector<Operation>& batch) {
  std::string regs, code;
  for (size_t k = 0; k < batch.size(); k++) {
    const Operation& o = batch[k];
    const std::string id = std::to_string(k) + "_";
    std::string line = o.text;
    const auto offset = [&](size_t operand) { return std::to_string((k * (kMaxSources + 1) + operand) * kThreads * 8); };
    const auto substitute = [&](char letter, const std::string& name) {
      for (size_t at = line.find(' '); (at = line.find(letter, at)) != std::string::npos; at += name.size()) line.replace(at, 1, name);
    };
    for (size_t i = 0; i < o.sources.size(); i++) {
      const std::string reg = "%s" + id + std::to_string(i);
      regs += "  .reg " + declared(o.sources[i]) + " " + reg + ";\n";
      if (o.sources[i] == "pred") {
        code += "  ld.global.u8 %t, [%in+" + offset(i) + "];\n  setp.ne.u16 " + reg + ", %t, 0;\n";
      } else {
        code += "  ld.global.b" + std::to_string(bits_of(o.sources[i])) + " " + reg + ", [%in+" + offset(i) + "];\n";
      }
      substitute("ABCEF"[i], reg);
    }
    regs += "  .reg " + declared(o.dest) + " %d" + id + ";\n  .reg .pred %q" + id + ";\n";
    substitute('D', "%d" + id);
    substitute('M', "%out+" + offset(2));
    const bool has_second = o.text.find('Q') != std::string::npos;
    substitute('Q', "%q" + id);
    code += "  " + line + ";\n";
    if (o.dest == "pred") code += "  selp.b16 %t, 1, 0, %d" + id + ";\n  st.global.b16 [%out+" + offset(0) + "], %t;\n";
    else code += "  st.global.b" + std::to_string(bits_of(o.dest)) + " [%out+" + offset(0) + "], %d" + id + ";\n";
    if (has_second) code += "  selp.b16 %t, 1, 0, %q" + id + ";\n  st.global.b16 [%out+" + offset(1) + "], %t;\n";
  }
  return ".version 8.5\n.target sm_90\n.address_size 64\n.visible .entry ops(.param .u64 in, .param .u64 out) {\n"
         "  .shared .align 16 .b8 cells[" + std::to_string(16 * kThreads) + "];\n  .reg .b64 %in, %out, %at;\n  .reg .b32 %i, %cell;\n  .reg .b16 %t;\n" + regs +
         "  ld.param.u64 %in, [in];\n  ld.param.u64 %out, [out];\n  mov.u32 %i, %tid.x;\n  mul.wide.u32 %at, %i, 8;\n  shl.b32 %cell, %i, 4;\n"
         "  add.u64 %in, %in, %at;\n  add.u64 %out, %out, %at;\n" + code + "  ret;\n}\n";
}

bool same_number(const std::string& type, uint64_t a, uint64_t b) {
  if (a == b) return true;
  if (type.ends_with("x2")) {
    const std::string half = type.substr(0, type.size() - 2);
    const int width = bits_of(half);
    const uint64_t mask = (1ull << width) - 1;
    return same_number(half, a & mask, b & mask) && same_number(half, a >> width & mask, b >> width & mask);
  }
  const auto is_nan = [&](uint64_t v) {
    if (type == "f16") return (v & 0x7fff) > 0x7c00;
    if (type == "bf16") return (v & 0x7fff) > 0x7f80;
    if (type == "f32") return (v & 0x7fffffff) > 0x7f800000;
    return type == "f64" && (v & ~(1ull << 63)) > 0x7ff0000000000000;
  };
  return is_nan(a) && is_nan(b);
}

void check(const std::vector<Operation>& operations) {
  constexpr size_t kBatch = 24;
  std::mt19937_64 rng(4242);
  int failures = 0;
  for (size_t from = 0; from < operations.size() && failures < 10; from += kBatch) {
    const std::vector<Operation> batch(operations.begin() + long(from), operations.begin() + long(std::min(from + kBatch, operations.size())));
    std::vector<uint64_t> in(batch.size() * (kMaxSources + 1) * kThreads);
    for (size_t k = 0; k < batch.size(); k++) {
      for (size_t i = 0; i < batch[k].sources.size(); i++) {
        for (uint32_t t = 0; t < kThreads; t++) {
          in[(k * (kMaxSources + 1) + i) * kThreads + t] = input_value(batch[k].sources[i], t, int(i), rng);
        }
      }
    }
    gwt::Experiment e(kernel_text(batch));
    ASSERT_TRUE(bool(e)) << batch[0].text;
    const std::vector<Argument> arguments = {Argument::buffer(in), Argument::buffer(std::vector<uint64_t>(in.size(), 0))};
    const auto a = e.interpret("ops", {1, kThreads}, arguments);
    const auto b = e.execute("ops", {1, kThreads}, arguments);
    ASSERT_EQ(a.error, "");
    ASSERT_EQ(b.error, "");
    const auto interpreted = a.read<uint64_t>(1), executed = b.read<uint64_t>(1);
    for (size_t k = 0; k < batch.size(); k++) {
      const size_t base = k * (kMaxSources + 1) * kThreads;
      for (uint32_t t = 0; t < kThreads; t++) {
        const bool same = same_number(batch[k].dest, interpreted[base + t], executed[base + t]) && interpreted[base + kThreads + t] == executed[base + kThreads + t];
        if (same) continue;
        std::string values;
        for (size_t i = 0; i < batch[k].sources.size(); i++) {
          char hex[32];
          std::snprintf(hex, sizeof hex, " %llx", static_cast<unsigned long long>(in[base + i * kThreads + t]));
          values += hex;
        }
        ADD_FAILURE() << batch[k].text << " of" << values << ": interpreter " << std::hex << interpreted[base + t] << ", lowered " << executed[base + t]
                      << ", second results " << interpreted[base + kThreads + t] << " " << executed[base + kThreads + t];
        if (++failures >= 10) return;
        break;
      }
    }
  }
}

// Short forms. n sources of the same type as the result.
void add(std::vector<Operation>& list, const std::string& opcode, int n, const std::string& dest, const std::string& source = "") {
  static constexpr const char* kLetters[] = {"A", "B", "C", "E", "F"};
  Operation o{opcode + " D", dest, {}};
  for (int i = 0; i < n; i++) o.text += std::string(", ") + kLetters[i], o.sources.push_back(source.empty() ? dest : source);
  list.push_back(std::move(o));
}
const std::vector<std::string> kInts = {"u16", "s16", "u32", "s32", "u64", "s64"}, kWords = {"u32", "s32", "u64", "s64"}, kBits = {"b16", "b32", "b64"};

// ---- tests ----

TEST(Operations, IntegerArithmetic) {
  std::vector<Operation> l;
  for (const std::string& t : kInts) {
    for (const char* op : {"add.", "sub.", "mul.lo.", "mul.hi.", "div.", "rem.", "min.", "max."}) add(l, op + t, 2, t);
    for (const char* op : {"mad.lo.", "mad.hi.", "sad.", "min.", "max."}) add(l, op + t, 3, t);
    if (t[0] == 's') for (const char* op : {"abs.", "neg."}) add(l, op + t, 1, t);
    if (t[0] == 's') for (const char* op : {"min.relu.", "max.relu."}) add(l, op + t, 2, t);
  }
  for (const auto& [t, w] : std::vector<std::pair<std::string, std::string>>{{"u16", "u32"}, {"s16", "s32"}, {"u32", "u64"}, {"s32", "s64"}}) {
    add(l, "mul.wide." + t, 2, w, t);
    l.push_back({"mad.wide." + t + " D, A, B, C", w, {t, t, w}});
  }
  for (const char* t : {"u32", "s32"}) {
    for (const char* op : {"mul24.lo.", "mul24.hi."}) add(l, std::string(op) + t, 2, t);
    for (const char* op : {"mad24.lo.", "mad24.hi."}) add(l, std::string(op) + t, 3, t);
  }
  add(l, "add.sat.s32", 2, "s32"), add(l, "sub.sat.s32", 2, "s32"), add(l, "mad.hi.sat.s32", 3, "s32"), add(l, "mad24.hi.sat.s32", 3, "s32");
  for (const char* t : {"u16x2", "s16x2"}) for (const char* op : {"add.", "sub.", "min.", "max."}) add(l, std::string(op) + t, 2, t);
  add(l, "min.relu.s16x2", 2, "s16x2"), add(l, "max.relu.s16x2", 2, "s16x2");
  for (const char* a : {"u32", "s32"}) {
    for (const char* b : {"u32", "s32"}) {
      for (const char* op : {"dp4a", "dp2a.lo", "dp2a.hi"}) l.push_back({std::string(op) + "." + a + "." + b + " D, A, B, C", "u32", {"b32", "b32", "b32"}});
    }
  }
  add(l, "clmad.lo.u64", 3, "u64"), add(l, "clmad.hi.u64", 3, "u64");
  check(l);
}

TEST(Operations, Carry) {
  std::vector<Operation> l;
  for (const std::string& t : kWords) {
    l.push_back({"add.cc." + t + " D, A, B; addc.cc." + t + " D, D, C; addc." + t + " D, D, E", t, {t, t, t, t}});
    l.push_back({"sub.cc." + t + " D, A, B; subc.cc." + t + " D, D, C; subc." + t + " D, D, E", t, {t, t, t, t}});
    for (const char* half : {"lo", "hi"}) {
      const std::string h = std::string(".") + half;
      l.push_back({"mad" + h + ".cc." + t + " D, A, B, C; madc" + h + ".cc." + t + " D, D, C, E; madc" + h + "." + t + " D, D, B, A", t, {t, t, t, t}});
      l.push_back({"add.cc." + t + " D, A, B; madc" + h + "." + t + " D, D, C, E; addc." + t + " D, D, 0", t, {t, t, t, t}});
    }
  }
  check(l);
}

TEST(Operations, Bits) {
  std::vector<Operation> l;
  for (const char* t : {"b32", "b64"}) {
    add(l, std::string("popc.") + t, 1, "u32", t), add(l, std::string("clz.") + t, 1, "u32", t), add(l, std::string("brev.") + t, 1, t);
    l.push_back({std::string("bfi.") + t + " D, A, B, C, E", t, {t, t, "u32", "u32"}});
  }
  for (const std::string& t : kWords) {
    add(l, "bfind." + t, 1, "u32", t), add(l, "bfind.shiftamt." + t, 1, "u32", t);
    l.push_back({"bfe." + t + " D, A, B, C", t, {t, "u32", "u32"}});
  }
  l.push_back({"fns.b32 D, A, B, C", "b32", {"b32", "b32", "s32"}});
  for (const char* mode : {"clamp", "wrap"}) {
    const std::string m = std::string(".") + mode;
    add(l, "bmsk" + m + ".b32", 2, "b32");
    for (const char* t : {".u32", ".s32"}) add(l, "szext" + m + t, 2, "b32");
    for (const char* side : {".l", ".r"}) add(l, "shf" + std::string(side) + m + ".b32", 3, "b32");
  }
  for (const std::string& t : kBits) {
    for (const char* op : {"and.", "or.", "xor."}) add(l, op + t, 2, t);
    add(l, "not." + t, 1, t), add(l, "cnot." + t, 1, t);
    l.push_back({"shl." + t + " D, A, B", t, {t, "u32"}});
    l.push_back({"shr." + t + " D, A, B", t, {t, "u32"}});
  }
  for (const std::string& t : kInts) l.push_back({"shr." + t + " D, A, B", t, {t, "u32"}});
  for (const char* op : {"and", "or", "xor"}) add(l, std::string(op) + ".pred", 2, "pred");
  add(l, "not.pred", 1, "pred");
  for (int lut : {0x00, 0x17, 0x80, 0x96, 0xca, 0xf8, 0xff, 0x3c}) l.push_back({"lop3.b32 D, A, B, C, " + std::to_string(lut), "b32", {"b32", "b32", "b32"}});
  for (const char* op : {"and", "or"}) l.push_back({std::string("lop3.") + op + ".b32 D|Q, A, B, C, 128, E", "b32", {"b32", "b32", "b32", "pred"}});
  add(l, "prmt.b32", 3, "b32");
  for (const char* mode : {"f4e", "b4e", "rc8", "ecl", "ecr", "rc16"}) add(l, std::string("prmt.b32.") + mode, 3, "b32");
  check(l);
}

// Video instructions: every kind, signedness and way to use the third operand.
TEST(Operations, Video) {
  const std::vector<std::string> types = {"u32", "s32"};
  const std::vector<std::string> source = {"b32", "b32", "b32"};
  std::vector<Operation> l;
  for (const std::string& a : types) {
    for (const std::string& b : types) {
      for (const std::string& d : types) {
        const std::string t = "." + d + "." + a + "." + b;
        for (const std::string op : {"vadd", "vsub", "vabsdiff", "vmin", "vmax"}) {
          l.push_back({op + t + " D, A, B", "b32", source}), l.push_back({op + t + ".sat D, A, B", "b32", source});
          l.push_back({op + t + ".sat D.b2, A.h1, B.b0, C", "b32", source}), l.push_back({op + t + " D.h1, A.b3, B, C", "b32", source});
          for (const std::string then : {".add", ".min", ".max"}) l.push_back({op + t + then + " D, A, B.h0, C", "b32", source}), l.push_back({op + t + ".sat" + then + " D, A, B, C", "b32", source});
        }
        for (const std::string op : {"vadd", "vsub", "vavrg", "vabsdiff", "vmin", "vmax"}) {
          l.push_back({op + "2" + t + " D, A, B, C", "b32", source}), l.push_back({op + "2" + t + ".sat D.h1, A.h03, B.h21, C", "b32", source});
          l.push_back({op + "4" + t + ".sat D, A, B, C", "b32", source}), l.push_back({op + "4" + t + ".add D.b310, A.b0246, B.b1357, C", "b32", source});
        }
        for (const std::string scale : {"", ".shr7", ".shr15", ".sat", ".sat.shr7"}) {
          l.push_back({"vmad" + t + scale + " D, A, B.h1, C", "b32", source}), l.push_back({"vmad" + t + scale + " D, -A, B, C", "b32", source});
          l.push_back({"vmad" + t + scale + " D, A, B, -C", "b32", source}), l.push_back({"vmad" + t + ".po" + scale + " D, A.b2, B, C", "b32", source});
        }
      }
      for (const std::string cmp : {".eq", ".ne", ".lt", ".le", ".gt", ".ge"}) {
        const std::string t = "." + a + "." + b + cmp;
        l.push_back({"vset" + t + " D, A.b1, B", "b32", source}), l.push_back({"vset" + t + ".max D, A, B, C", "b32", source});
        l.push_back({"vset2" + t + " D.h0, A, B, C", "b32", source}), l.push_back({"vset4" + t + ".add D, A, B, C", "b32", source});
      }
    }
    for (const std::string& d : types) {
      for (const std::string mode : {".clamp", ".wrap"}) {
        const std::string t = "." + d + "." + a + ".u32" + mode;
        l.push_back({"vshl" + t + " D, A, B", "b32", source}), l.push_back({"vshl" + t + " D.b1, A.h0, B.b3, C", "b32", source});
        l.push_back({"vshr" + t + ".sat D, A, B", "b32", source}), l.push_back({"vshr" + t + ".min D, A, B.b0, C", "b32", source});
      }
    }
  }
  check(l);
}

TEST(Operations, Comparisons) {
  std::vector<Operation> l;
  const std::vector<std::string> ordered = {"eq", "ne", "lt", "le", "gt", "ge"}, unordered = {"equ", "neu", "ltu", "leu", "gtu", "geu", "num", "nan"};
  for (const std::string& t : {"u16", "s16", "u32", "s32", "u64", "s64", "f16", "bf16", "f32", "f64"}) {
    std::vector<std::string> ops = ordered;
    if (is_float(t)) ops.insert(ops.end(), unordered.begin(), unordered.end());
    for (const std::string& op : ops) {
      add(l, "setp." + op + "." + t, 2, "pred", t);
      if (t == "f32") add(l, "setp." + op + ".ftz." + t, 2, "pred", t);
    }
    for (const char* combine : {"and", "or", "xor"}) l.push_back({"setp.lt." + std::string(combine) + "." + t + " D|Q, A, B, C", "pred", {t, t, "pred"}});
    l.push_back({"setp.eq.and." + t + " D|Q, A, B, !C", "pred", {t, t, "pred"}});
    if (t == "bf16") continue;
    add(l, "set.le.u32." + t, 2, "u32", t);
    add(l, "set.gt.f32." + t, 2, "f32", t);
    l.push_back({"set.ne.xor.s32." + t + " D, A, B, C", "s32", {t, t, "pred"}});
  }
  for (const char* op : {"lo", "ls", "hi", "hs"}) add(l, std::string("setp.") + op + ".u32", 2, "pred", "u32");
  for (const char* t : {"b16", "b32", "b64"}) add(l, std::string("setp.eq.") + t, 2, "pred", t), add(l, std::string("setp.ne.") + t, 2, "pred", t);
  for (const char* t : {"f16x2", "bf16x2"}) {
    l.push_back({std::string("setp.lt.") + t + " D|Q, A, B", "pred", {t, t}});
    l.push_back({std::string("setp.geu.or.") + t + " D|Q, A, B, C", "pred", {t, t, "pred"}});
  }
  for (const std::string& t : {"b16", "b32", "b64", "f16", "f32", "f64"}) l.push_back({"selp." + t + " D, A, B, C", t, {t, t, "pred"}});
  for (const std::string& t : {"b16", "b32", "b64", "s32", "u64", "f32", "f64"}) {
    l.push_back({"slct." + t + ".s32 D, A, B, C", t, {t, t, "s32"}});
    l.push_back({"slct." + t + ".f32 D, A, B, C", t, {t, t, "f32"}});
    l.push_back({"slct.ftz." + t + ".f32 D, A, B, C", t, {t, t, "f32"}});
  }
  check(l);
}

TEST(Operations, FloatArithmetic) {
  std::vector<Operation> l;
  for (const std::string& t : {"f32", "f64"}) {
    for (const std::string& ftz : {"", ".ftz"}) {
      if (t == "f64" && !ftz.empty()) continue;
      for (const std::string& mode : {"", ".rn", ".rz", ".rm", ".rp"}) {
        for (const char* op : {"add", "sub", "mul"}) add(l, op + mode + ftz + "." + t, 2, t);
        if (mode.empty()) continue;
        for (const char* op : {"fma", "mad"}) add(l, op + mode + ftz + "." + t, 3, t);
        add(l, "div" + mode + ftz + "." + t, 2, t);
        for (const char* op : {"rcp", "sqrt"}) add(l, op + mode + ftz + "." + t, 1, t);
      }
      for (const char* op : {"min", "max"}) {
        add(l, op + ftz + "." + t, 2, t);
        if (t == "f64") continue;
        add(l, op + ftz + ".NaN." + t, 2, t), add(l, op + ftz + "." + t, 3, t), add(l, op + ftz + ".NaN." + t, 3, t);
        add(l, op + ftz + ".NaN.abs." + t, 2, t), add(l, op + ftz + ".xorsign.abs." + t, 2, t);
      }
      for (const char* op : {"abs", "neg"}) add(l, op + ftz + "." + t, 1, t);
    }
    add(l, "copysign." + t, 2, t);
    for (const char* test : {"finite", "infinite", "number", "notanumber", "normal", "subnormal"}) add(l, std::string("testp.") + test + "." + t, 1, "pred", t);
  }
  for (const std::string& ftz : {"", ".ftz"}) {
    for (const char* op : {"add", "sub", "mul"}) add(l, op + ftz + ".sat.f32", 2, "f32");
    add(l, "fma.rn" + ftz + ".sat.f32", 3, "f32");
    add(l, "div.full" + ftz + ".f32", 2, "f32"), add(l, "div.approx" + ftz + ".f32", 2, "f32");
  }
  add(l, "rcp.approx.ftz.f64", 1, "f64"), add(l, "rsqrt.approx.ftz.f64", 1, "f64");
  check(l);
}

TEST(Operations, HalfPrecision) {
  std::vector<Operation> l;
  for (const std::string& t : {"f16", "bf16", "f16x2", "bf16x2"}) {
    for (const char* op : {"add", "sub", "mul"}) {
      add(l, op + ("." + t), 2, t), add(l, op + (".rn." + t), 2, t);
      if (t.starts_with("f16")) add(l, op + (".sat." + t), 2, t);
    }
    add(l, "fma.rn." + t, 3, t);
    if (t.starts_with("f16")) add(l, "fma.rn.sat." + t, 3, t);
    for (const char* op : {"min", "max"}) add(l, op + ("." + t), 2, t), add(l, op + (".NaN." + t), 2, t);
    for (const char* op : {"abs", "neg"}) add(l, op + ("." + t), 1, t);
  }
  for (const char* op : {"add", "sub", "fma"}) add(l, op + std::string(op[0] == 'f' ? ".rn" : "") + ".f32x2", op[0] == 'f' ? 3 : 2, "f32x2");
  for (const char* t : {"f16", "bf16"}) {  // mixed precision
    l.push_back({std::string("add.f32.") + t + " D, A, B", "f32", {t, "f32"}});
    l.push_back({std::string("sub.rz.f32.") + t + " D, A, B", "f32", {t, "f32"}});
    l.push_back({std::string("fma.rn.f32.") + t + " D, A, B, C", "f32", {t, t, "f32"}});
    l.push_back({std::string("fma.rp.sat.f32.") + t + " D, A, B, C", "f32", {t, t, "f32"}});
  }
  check(l);
}

TEST(Operations, Conversions) {
  std::vector<Operation> l;
  const std::vector<std::string> ints = {"u8", "s8", "u16", "s16", "u32", "s32", "u64", "s64"}, floats = {"f16", "f32", "f64"};
  const auto cvt = [&](const std::string& mods, const std::string& to, const std::string& from) {
    l.push_back({"cvt" + mods + "." + to + "." + from + " D, A", to, {from}});
  };
  for (const std::string& to : ints) {
    for (const std::string& from : ints) cvt("", to, from), cvt(".sat", to, from);
    for (const std::string& from : {"f16", "bf16", "f32", "f64"}) {
      for (const char* mode : {".rni", ".rzi", ".rmi", ".rpi"}) cvt(mode, to, from);
    }
    cvt(".ftz.rzi", to, "f32"), cvt(".ftz.rpi", to, "f32");
    for (const std::string& f : {"f16", "bf16", "f32", "f64"}) {
      for (const char* mode : {".rn", ".rz", ".rm", ".rp"}) cvt(mode, f, to);
    }
  }
  for (const std::string& mode : {".rn", ".rz", ".rm", ".rp"}) {
    cvt(mode, "f32", "f64"), cvt(mode + ".ftz", "f32", "f64"), cvt(mode, "f16", "f32"), cvt(mode + ".ftz", "f16", "f32"), cvt(mode, "f16", "f64");
    cvt(mode, "bf16", "f32"), cvt(mode, "bf16", "f64"), cvt(mode, "bf16", "f16");
  }
  for (const char* from : {"f16", "bf16"}) cvt("", "f32", from), cvt("", "f64", from), cvt(".ftz", "f32", from);
  cvt("", "f64", "f32"), cvt(".ftz", "f64", "f32"), cvt(".sat", "f64", "f32");
  for (const std::string& t : floats) {
    cvt("", t, t), cvt(".sat", t, t);
    for (const char* mode : {".rni", ".rzi", ".rmi", ".rpi"}) cvt(mode, t, t), cvt(std::string(mode) + ".sat", t, t);
  }
  cvt(".ftz", "f32", "f32"), cvt(".ftz.sat", "f32", "f32"), cvt(".ftz.rmi", "f32", "f32");
  cvt(".rn.sat", "f32", "f64"), cvt(".rn.sat", "f16", "f32"), cvt(".rn.relu", "f16", "f32"), cvt(".rn.satfinite", "f16", "f32"), cvt(".rn.relu.satfinite", "bf16", "f32");
  for (const char* t : {"f16x2", "bf16x2"}) {
    l.push_back({std::string("cvt.rn.") + t + ".f32 D, A, B", t, {"f32", "f32"}});
    l.push_back({std::string("cvt.rn.relu.") + t + ".f32 D, A, B", t, {"f32", "f32"}});
  }
  check(l);
}

// The value left in memory and the value returned, in both memories.
TEST(Operations, Atomics) {
  std::vector<Operation> l;
  const auto both = [&](const std::string& op, const std::string& t, int sources) {
    const std::string operands = sources == 3 ? "B, C" : "B";
    for (const auto& [space, address] : {std::pair<std::string, std::string>{"shared", "[cells+%cell]"}, {"global", "[M]"}}) {
      const std::string first = "st." + space + "." + t + " " + address + ", A; atom." + space + "." + op + "." + t + " D, " + address + ", " + operands;
      l.push_back({first, t, std::vector<std::string>(size_t(sources), t)});
      l.push_back({first + "; ld." + space + "." + t + " D, " + address, t, std::vector<std::string>(size_t(sources), t)});
    }
  };
  for (const char* t : {"b32", "b64"}) for (const char* op : {"and", "or", "xor", "exch"}) both(op, t, 2);
  for (const char* t : {"b16", "b32", "b64"}) both("cas", t, 3);
  for (const std::string& t : kWords) for (const char* op : {"add", "min", "max"}) both(op, t, 2);
  for (const char* op : {"inc", "dec"}) both(op, "u32", 2);
  both("add", "f32", 2), both("add", "f64", 2), both("add.noftz", "f16", 2);
  check(l);
}

TEST(Operations, Approximations) {
  std::vector<Operation> l;
  for (const char* op : {"rcp", "sqrt", "rsqrt", "sin", "cos", "lg2", "ex2", "tanh"}) {
    add(l, std::string(op) + ".approx.f32", 1, "f32"), add(l, std::string(op) + ".approx.ftz.f32", 1, "f32");
  }
  add(l, "rsqrt.approx.f64", 1, "f64");
  for (const char* t : {"f16", "bf16", "f16x2", "bf16x2"}) for (const char* op : {"ex2", "tanh"}) add(l, std::string(op) + ".approx." + t, 1, t);
  check(l);
}

// A guard that is false leaves all results alone, also the second one.
TEST(Operations, Guards) {
  std::vector<Operation> l;
  l.push_back({"mov.b32 D, B; @C add.u32 D, A, 5; @!C mul.lo.u32 D, D, 3", "u32", {"u32", "u32", "pred"}});
  l.push_back({"mov.b32 D, B; @C div.s32 D, A, D", "s32", {"s32", "s32", "pred"}});
  l.push_back({"mov.b32 D, B; setp.eq.u32 Q, 0, 0; @C setp.lt.u32 Q, A, B; @C add.f32 D, D, D", "f32", {"u32", "f32", "pred"}});
  l.push_back({"add.cc.u32 D, A, B; @C add.cc.u32 D, 0, 0; addc.u32 D, A, B", "u32", {"u32", "u32", "pred"}});
  check(l);
}

}  // namespace
