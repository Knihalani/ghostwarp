// Every instruction form of asm.h with random operands, disassembled by LLVM and compared with the intended text.
#include "fft/asm.h"

#include <gtest/gtest.h>
#include <llvm-c/Disassembler.h>
#include <llvm-c/Target.h>

#include <functional>
#include <random>
#include <string>

namespace {
using namespace gw::fft;
using std::string;

const char* const kGpr[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
const char* const kGpr32[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d"};

struct Disassembler {
  LLVMDisasmContextRef c;
  Disassembler() {
    LLVMInitializeX86TargetInfo(); LLVMInitializeX86TargetMC(); LLVMInitializeX86Disassembler();
    c = LLVMCreateDisasmCPUFeatures("x86_64-linux-gnu", "sapphirerapids", "", nullptr, 0, nullptr, nullptr);
    if (c) LLVMSetDisasmOptions(c, LLVMDisassembler_Option_AsmPrinterVariant);
  }
  ~Disassembler() { if (c) LLVMDisasmDispose(c); }
  // All of `code` as one instruction, white space normalised; "?" if it is not one instruction.
  string operator()(std::vector<uint8_t> code) {
    char s[256];
    const size_t n = LLVMDisasmInstruction(c, code.data(), code.size(), 0, s, sizeof s);
    if (n != code.size()) return "? (" + std::to_string(n) + " of " + std::to_string(code.size()) + " bytes)";
    string o;
    for (const char* p = s; *p; p++) if (*p != ' ' && *p != '\t') o += *p;
    return o;
  }
};

struct Rand {
  std::mt19937 g{12345};
  int upto(int n) { return int(g() % unsigned(n)); }
  int z() { return upto(32); }
  Gpr gpr() { return Gpr(upto(16)); }
  Mem mem(bool bcast = false) {
    static const int32_t d[] = {0, 1, 4, 8, 16, 32, 64, -64, -128, 127, 128, 508, 512, 1016, 2032, 4064, 8128, 8192, -8192, -8256, 65536, 1 << 20, -(1 << 20)};
    return Mem{gpr(), upto(3) ? d[upto(sizeof d / sizeof *d)] : int32_t(g() >> 4) - (1 << 27), bcast};
  }
};
string reg(int r, int bytes) { return (bytes == 64 ? "zmm" : bytes == 32 ? "ymm" : "xmm") + std::to_string(r); }
string addr(const Mem& m) { return string("[") + kGpr[m.base] + (m.disp ? (m.disp < 0 ? "-" : "+") + std::to_string(m.disp < 0 ? -int64_t(m.disp) : int64_t(m.disp)) : "") + "]"; }
string width(int bytes) { return bytes == 64 ? "zmmwordptr" : bytes == 32 ? "ymmwordptr" : bytes == 16 ? "xmmwordptr" : bytes == 8 ? "qwordptr" : "dwordptr"; }

TEST(FftAsm, VectorInstructionsAreEncodedAsIntended) {
  Disassembler dis;
  ASSERT_TRUE(dis.c);
  Rand r;
  for (int round = 0; round < 400; round++) {
    for (bool dbl : {false, true}) for (int vl : {64, 32, 16}) {
      const int d = r.z(), a = r.z(), b = r.z(), k = r.upto(8), elt = dbl ? 8 : 4;
      const bool zero = k && r.upto(2);
      const string s = dbl ? "pd" : "ps", V = reg(d, vl), A = reg(a, vl), B = reg(b, vl), mask = k ? "{k" + std::to_string(k) + "}" : "", zmask = zero ? mask + "{z}" : mask;
      auto is = [&](const string& want, const std::function<void(Asm&)>& f) {
        Asm x(dbl, vl);
        f(x);
        EXPECT_EQ(dis(x.code), want);
      };
      const Mem m = r.mem(), bc = r.mem(true);
      const string M = width(vl) + addr(m), BC = width(elt) + addr(bc) + "{1to" + std::to_string(vl / elt) + "}";
      is("vmovup" + s.substr(1) + V + zmask + "," + M, [&](Asm& x) { x.load(d, m, k, zero); });
      is("vmovup" + s.substr(1) + M + mask + "," + V, [&](Asm& x) { x.store(m, d, k); });
      is("vmovnt" + s + M + "," + V, [&](Asm& x) { x.store_nt(m, d); });
      is("vmovap" + s.substr(1) + V + "," + A, [&](Asm& x) { x.mov(d, a); });
      const std::pair<VOp, const char*> ops[] = {{kAdd, "vadd"}, {kMul, "vmul"}, {kSub, "vsub"}, {kUnpckLo, "vunpckl"}, {kUnpckHi, "vunpckh"}, {kXor, "vxor"}, {kAndn, "vandn"}};
      for (auto& [o, name] : ops) {
        is(name + s + V + mask + "," + A + "," + B, [&, o = o](Asm& x) { x.op(o, d, a, b, k); });
        is(name + s + V + mask + "," + A + "," + M, [&, o = o](Asm& x) { x.op(o, d, a, m, k); });
        is(name + s + V + mask + "," + A + "," + BC, [&, o = o](Asm& x) { x.op(o, d, a, bc, k); });
      }
      const std::pair<FmaOp, const char*> fmas[] = {{kFmadd, "vfmadd"}, {kFmsub, "vfmsub"}, {kFnmadd, "vfnmadd"}, {kFnmsub, "vfnmsub"}, {kFmaddsub, "vfmaddsub"}, {kFmsubadd, "vfmsubadd"}};
      const std::pair<FmaForm, const char*> forms[] = {{k132, "132"}, {k213, "213"}, {k231, "231"}};
      for (auto& [o, name] : fmas) for (auto& [f, digits] : forms) {
        is(string(name) + digits + s + V + mask + "," + A + "," + B, [&, o = o, f = f](Asm& x) { x.fma(o, f, d, a, b, k); });
        is(string(name) + digits + s + V + mask + "," + A + "," + M, [&, o = o, f = f](Asm& x) { x.fma(o, f, d, a, m, k); });
        is(string(name) + digits + s + V + mask + "," + A + "," + BC, [&, o = o, f = f](Asm& x) { x.fma(o, f, d, a, bc, k); });
      }
      const int imm = r.upto(vl == 64 && dbl ? 256 : dbl ? 1 << (vl / 8) : 256), imm4 = r.upto(4);
      const string I = "," + std::to_string(imm);
      is("vshuf" + s + V + "," + A + "," + B + I, [&](Asm& x) { x.shufp(d, a, b, imm); });
      is("vshuf" + s + V + "," + A + "," + M + I, [&](Asm& x) { x.shufp(d, a, m, imm); });
      for (bool hi : {false, true}) {
        const string name = hi ? "vunpckhpd" : "vunpcklpd";
        is(name + V + "," + A + "," + B, [&](Asm& x) { x.unpck64(hi, d, a, b); });
        is(name + V + "," + A + "," + M, [&](Asm& x) { x.unpck64(hi, d, a, m); });
      }
      is("vpermil" + s + V + "," + A + I, [&](Asm& x) { x.perm_in128(d, a, imm); });
      is("vpermil" + s + V + "," + M + I, [&](Asm& x) { x.perm_in128(d, m, imm); });
      is("vpermt2" + s + V + "," + A + "," + B, [&](Asm& x) { x.permt2(d, a, b); });
      is("vpermt2" + s + V + "," + A + "," + M, [&](Asm& x) { x.permt2(d, a, m); });
      is("vpermi2" + s + V + "," + A + "," + B, [&](Asm& x) { x.permi2(d, a, b); });
      is("vpermi2" + s + V + "," + A + "," + M, [&](Asm& x) { x.permi2(d, a, m); });
      if (!(dbl && vl == 16)) {
        Mem e = r.mem();
        is((dbl ? "vbroadcastsd" : "vbroadcastss") + V + "," + width(elt) + addr(e), [&](Asm& x) { x.bcast_elt(d, e); });
      }
      if (vl >= 32) {
        const string name = dbl ? "vshuff64x2" : "vshuff32x4", J = "," + std::to_string(vl == 32 ? imm4 : imm);
        is(name + V + "," + A + "," + B + J, [&](Asm& x) { x.shuf128(d, a, b, vl == 32 ? imm4 : imm); });
        is(name + V + "," + A + "," + M + J, [&](Asm& x) { x.shuf128(d, a, m, vl == 32 ? imm4 : imm); });
        is("vperm" + s + V + "," + A + "," + B, [&](Asm& x) { x.permv(d, a, b); });
        is("vperm" + s + V + "," + A + "," + M, [&](Asm& x) { x.permv(d, a, m); });
        const string Q = "xmmwordptr" + addr(m), L = "," + std::to_string(imm4 % (vl / 16));
        is("vextractf32x4" + Q + "," + V + L, [&](Asm& x) { x.extract128(m, d, imm4 % (vl / 16)); });
        is("vinsertf32x4" + V + "," + A + "," + Q + L, [&](Asm& x) { x.insert128(d, a, m, imm4 % (vl / 16)); });
        is("vbroadcastf32x4" + V + mask + "," + Q, [&](Asm& x) { x.bcast128(d, m, k); });
      }
      if (vl == 64) {
        const string Q = "ymmwordptr" + addr(m), L = "," + std::to_string(imm4 & 1);
        is("vextractf64x4" + Q + "," + V + L, [&](Asm& x) { x.extract256(m, d, imm4 & 1); });
        is("vinsertf64x4" + V + "," + A + "," + Q + L, [&](Asm& x) { x.insert256(d, a, m, imm4 & 1); });
        for (int bytes : {16, 32}) {
          is("vmovup" + s.substr(1) + width(bytes) + addr(m) + "," + reg(d, bytes), [&](Asm& x) { x.store_low(m, d, bytes); });
          is("vmovup" + s.substr(1) + reg(d, bytes) + "," + width(bytes) + addr(m), [&](Asm& x) { x.load_low(d, m, bytes); });
        }
      }
    }
    if (testing::Test::HasFailure()) return;
  }
}

TEST(FftAsm, GeneralInstructionsAreEncodedAsIntended) {
  Disassembler dis;
  ASSERT_TRUE(dis.c);
  Rand r;
  for (int round = 0; round < 2000; round++) {
    const Gpr d = r.gpr(), s = r.gpr();
    const Mem m = r.mem();
    const int32_t v = r.mem().disp | 1;
    const string D = kGpr[d], S = kGpr[s], M = "qwordptr" + addr(m), I = std::to_string(v);
    auto is = [&](const string& want, const std::function<void(Asm&)>& f) { Asm x(false); f(x); EXPECT_EQ(dis(x.code), want); };
    is("mov" + D + "," + S, [&](Asm& x) { x.mov(d, s); });
    is("mov" + D + "," + M, [&](Asm& x) { x.mov(d, m); });
    is("mov" + M + "," + S, [&](Asm& x) { x.mov(m, s); });
    is("lea" + D + "," + addr(m), [&](Asm& x) { x.lea(d, m); });
    is("add" + D + "," + S, [&](Asm& x) { x.add(d, s); });
    is("sub" + D + "," + S, [&](Asm& x) { x.sub(d, s); });
    is("cmp" + D + "," + S, [&](Asm& x) { x.cmp(d, s); });
    is("cmove" + D + "," + S, [&](Asm& x) { x.cmov_eq(d, s); });
    is("add" + D + "," + I, [&](Asm& x) { x.add(d, int64_t(v)); });
    is("sub" + D + "," + I, [&](Asm& x) { x.sub(d, v); });
    is("and" + D + "," + I, [&](Asm& x) { x.and_(d, v); });
    is("cmp" + D + "," + I, [&](Asm& x) { x.cmp(d, v); });
    is("shr" + D + ",16", [&](Asm& x) { x.shr(d, 16); });
    is("push" + D, [&](Asm& x) { x.push(d); });
    is("pop" + D, [&](Asm& x) { x.pop(d); });
    is(string("mov") + kGpr32[d] + "," + std::to_string(v & 0x7FFFFFFF), [&](Asm& x) { x.mov_imm(d, v & 0x7FFFFFFF); });
    is("movabs" + D + "," + std::to_string(-int64_t(v & 0x7FFFFFFF) - 1), [&](Asm& x) { x.mov_imm(d, -int64_t(v & 0x7FFFFFFF) - 1); });
    const int k = 1 + r.upto(7);
    is("kmovdk" + std::to_string(k) + "," + kGpr32[d], [&](Asm& x) { x.kmov(k, d); });
    const char* const hint[] = {"prefetchw", "prefetcht0", "prefetcht1", "prefetcht2"};
    const int h = r.upto(4);
    is(string(hint[h]) + "byteptr" + addr(m), [&](Asm& x) { x.prefetch(m, h); });
    if (testing::Test::HasFailure()) return;
  }
  auto is = [&](const string& want, const std::function<void(Asm&)>& f) { Asm x(false); f(x); EXPECT_EQ(dis(x.code), want); };
  is("ret", [](Asm& x) { x.ret(); });
  is("sfence", [](Asm& x) { x.sfence(); });
  is("vzeroupper", [](Asm& x) { x.vzeroupper(); });
}

}  // namespace
