// asm.h - the few x86-64 instructions the FFT generator needs, encoded directly. Private to src/fft.
//
// Vector instructions are EVEX-encoded with a vector length of 64, 32 or 16 bytes (AVX512F/DQ/BW/VL, tier Avx512Base). tests/asm_test.cpp disassembles every
// form with llvm-mc and compares.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace gw::fft {

enum Gpr : int8_t { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };

struct Mem {
  Gpr base = RAX;
  int32_t disp = 0;
  bool bcast = false;  // one element, broadcast to all lanes
};

// 0F-map arithmetic opcodes, valid for ps and pd
enum VOp : uint8_t { kAdd = 0x58, kMul = 0x59, kSub = 0x5C, kUnpckLo = 0x14, kUnpckHi = 0x15, kXor = 0x57, kAndn = 0x55 };
// Fused multiply-add. Base opcodes of the 132 form; +0x10 = 213, +0x20 = 231.
enum FmaOp : uint8_t { kFmadd = 0x98, kFmsub = 0x9A, kFnmadd = 0x9C, kFnmsub = 0x9E, kFmaddsub = 0x96, kFmsubadd = 0x97 };
enum FmaForm : uint8_t { k132 = 0, k213 = 0x10, k231 = 0x20 };

class Asm {
 public:
  explicit Asm(bool dbl, int vl = 64) : dbl_(dbl), vl_(vl) {}
  std::vector<uint8_t> code;
  void set_vl(int vl) { vl_ = vl; }
  int vl() const { return vl_; }

  // --- vector ---
  void load(int d, Mem m, int k = 0, bool zero = false) { ev(1, dbl_, dbl_, 0x10, d, 0, m, vl_, k, zero); }  // vmovups; broadcasts become vbroadcastss/sd
  void loada(int d, Mem m);
  void store(Mem m, int s, int k = 0) { ev(1, dbl_, dbl_, 0x11, s, 0, m, vl_, k); }
  void store_nt(Mem m, int s) { ev(1, dbl_, dbl_, 0x2B, s, 0, m, vl_); }
  void mov(int d, int s) { ev(1, dbl_, dbl_, 0x28, d, 0, s); }
  void op(VOp o, int d, int a, int b, int k = 0) { ev(1, dbl_, dbl_, o, d, a, b, -1, k); }
  void op(VOp o, int d, int a, Mem b, int k = 0) { ev(1, dbl_, dbl_, o, d, a, b, full(b), k); }
  void fma(FmaOp o, FmaForm f, int d, int v, int b, int k = 0) { ev(2, 1, dbl_, uint8_t(uint8_t(o) + uint8_t(f)), d, v, b, -1, k); }
  void fma(FmaOp o, FmaForm f, int d, int v, Mem b, int k = 0) { ev(2, 1, dbl_, uint8_t(uint8_t(o) + uint8_t(f)), d, v, b, full(b), k); }
  void shufp(int d, int a, int b, int imm) { ev(1, dbl_, dbl_, 0xC6, d, a, b, imm); }
  void shufp(int d, int a, Mem b, int imm) { ev(1, dbl_, dbl_, 0xC6, d, a, b, full(b), 0, false, imm); }
  void unpck64(bool hi, int d, int a, int b) { ev(1, 1, 1, hi ? 0x15 : 0x14, d, a, b); }          // vunpck[lh]pd whatever the element type
  void unpck64(bool hi, int d, int a, Mem b) { ev(1, 1, 1, hi ? 0x15 : 0x14, d, a, b, vl_); }
  void shuf128(int d, int a, int b, int imm) { ev(3, 1, dbl_, 0x23, d, a, b, imm); }                 // vshuff32x4 / vshuff64x2
  void shuf128(int d, int a, Mem b, int imm) { ev(3, 1, dbl_, 0x23, d, a, b, vl_, 0, false, imm); }
  void perm_in128(int d, int a, int imm) { ev(3, 1, dbl_, dbl_ ? 0x05 : 0x04, d, 0, a, imm); }       // vpermilps / vpermilpd
  void perm_in128(int d, Mem a, int imm) { ev(3, 1, dbl_, dbl_ ? 0x05 : 0x04, d, 0, a, full(a), 0, false, imm); }
  void permt2(int d, int idx, int b) { ev(2, 1, dbl_, 0x7F, d, idx, b); }                            // d = lanes of (d, b) picked by idx
  void permt2(int d, int idx, Mem b) { ev(2, 1, dbl_, 0x7F, d, idx, b, full(b)); }
  void permi2(int d, int a, int b) { ev(2, 1, dbl_, 0x77, d, a, b); }                                // d = lanes of (a, b) picked by d
  void permi2(int d, int a, Mem b) { ev(2, 1, dbl_, 0x77, d, a, b, full(b)); }
  void permv(int d, int idx, int a) { ev(2, 1, dbl_, 0x16, d, idx, a); }                             // vpermps / vpermpd
  void permv(int d, int idx, Mem a) { ev(2, 1, dbl_, 0x16, d, idx, a, full(a)); }
  void extract128(Mem m, int s, int lane) { ev(3, 1, 0, 0x19, s, 0, m, 16, 0, false, lane); }     // vextractf32x4 to memory
  void extract256(Mem m, int s, int half) { ev(3, 1, 1, 0x1B, s, 0, m, 32, 0, false, half); }     // vextractf64x4 to memory
  void store_low(Mem m, int s, int bytes) { int v = vl_; vl_ = bytes; ev(1, dbl_, dbl_, 0x11, s, 0, m, bytes); vl_ = v; }
  void insert128(int d, int a, Mem m, int lane) { ev(3, 1, 0, 0x18, d, a, m, 16, 0, false, lane); }
  void insert256(int d, int a, Mem m, int half) { ev(3, 1, 1, 0x1A, d, a, m, 32, 0, false, half); }
  void load_low(int d, Mem m, int bytes) { int v = vl_; vl_ = bytes; ev(1, dbl_, dbl_, 0x10, d, 0, m, bytes); vl_ = v; }
  void bcast128(int d, Mem m, int k = 0) { ev(2, 1, 0, 0x1A, d, 0, m, 16, k); }                   // vbroadcastf32x4
  void vzeroupper() { b3(0xC5, 0xF8, 0x77); }
  void kmov(int k, Gpr r) {                                                                       // kmovd k, r32
    code.push_back(0xC4); code.push_back(r < 8 ? 0xE1 : 0xC1); code.push_back(0x7B); code.push_back(0x92);
    code.push_back(uint8_t(0xC0 | k << 3 | (r & 7)));
  }

  // --- general purpose, 64 bit ---
  void mov(Gpr d, Gpr s) { rex(s, d); code.push_back(0x89); modrr(s, d); }
  void mov_imm(Gpr d, int64_t v) {
    if (v >= 0 && v <= INT32_MAX) { if (d >= 8) code.push_back(0x41); code.push_back(uint8_t(0xB8 | (d & 7))); i32(int32_t(v)); }
    else { code.push_back(uint8_t(0x48 | (d >= 8))); code.push_back(uint8_t(0xB8 | (d & 7))); i64(v); }
  }
  void mov(Gpr d, Mem m) { rex(d, m.base); code.push_back(0x8B); modrm(d, m); }
  void mov(Mem m, Gpr s) { rex(s, m.base); code.push_back(0x89); modrm(s, m); }
  void lea(Gpr d, Mem m) { rex(d, m.base); code.push_back(0x8D); modrm(d, m); }
  void add(Gpr d, Gpr s) { rex(s, d); code.push_back(0x01); modrr(s, d); }
  void sub(Gpr d, Gpr s) { rex(s, d); code.push_back(0x29); modrr(s, d); }
  void add(Gpr d, int64_t v) { if (v) alu(0, d, int32_t(v)); }
  void and_(Gpr d, int32_t v) { alu(4, d, v); }
  void sub(Gpr d, int32_t v) { if (v) alu(5, d, v); }
  void cmp(Gpr d, int32_t v) { alu(7, d, v); }
  void cmp(Gpr a, Gpr b) { rex(b, a); code.push_back(0x39); modrr(b, a); }
  void cmov_eq(Gpr d, Gpr s) { rex(d, s); code.push_back(0x0F); code.push_back(0x44); modrr(d, s); }
  void shr(Gpr d, int n) { rex(RAX, d); code.push_back(0xC1); code.push_back(uint8_t(0xE8 | (d & 7))); code.push_back(uint8_t(n)); }
  void push(Gpr r) { if (r >= 8) code.push_back(0x41); code.push_back(uint8_t(0x50 | (r & 7))); }
  void pop(Gpr r) { if (r >= 8) code.push_back(0x41); code.push_back(uint8_t(0x58 | (r & 7))); }
  void prefetch(Mem m, int hint) {  // 0 = prefetchw, 1 = t0, 2 = t1, 3 = t2
    if (m.base >= 8) code.push_back(0x41);
    code.push_back(0x0F); code.push_back(hint == 0 ? 0x0D : 0x18); modrm(Gpr(hint == 0 ? 1 : hint), m);
  }
  void ret() { code.push_back(0xC3); }
  void sfence() { b3(0x0F, 0xAE, 0xF8); }

  using Label = size_t;
  Label here() const { return code.size(); }
  void align(int n) {  // with long nops, which cost one slot each
    static const uint8_t nop[9][9] = {{0x90}, {0x66, 0x90}, {0x0F, 0x1F, 0}, {0x0F, 0x1F, 0x40, 0}, {0x0F, 0x1F, 0x44, 0, 0}, {0x66, 0x0F, 0x1F, 0x44, 0, 0},
      {0x0F, 0x1F, 0x80, 0, 0, 0, 0}, {0x0F, 0x1F, 0x84, 0, 0, 0, 0, 0}, {0x66, 0x0F, 0x1F, 0x84, 0, 0, 0, 0, 0}};
    while (size_t r = code.size() % size_t(n)) { size_t k = size_t(n) - r; if (k > 9) k = 9; code.insert(code.end(), nop[k - 1], nop[k - 1] + k); }
  }
  void jnz(Label to) { code.push_back(0x0F); code.push_back(0x85); i32(int32_t(int64_t(to) - int64_t(code.size() + 4))); }
  size_t jcc_fwd(uint8_t cc) { code.push_back(0x0F); code.push_back(cc); i32(0); return code.size(); }   // 0x84 = je, 0x85 = jne; bind() fills in the target
  void jmp(Label to) { code.push_back(0xE9); i32(int32_t(int64_t(to) - int64_t(code.size() + 4))); }
  void bind(size_t fwd) { int32_t d = int32_t(code.size() - fwd); memcpy(&code[fwd - 4], &d, 4); }

 private:
  bool dbl_;
  int vl_;
  int full(const Mem& m) const { return m.bcast ? (dbl_ ? 8 : 4) : vl_; }
  void b3(uint8_t a, uint8_t b, uint8_t c) { code.push_back(a); code.push_back(b); code.push_back(c); }
  void i32(int32_t v) { uint8_t b[4]; memcpy(b, &v, 4); code.insert(code.end(), b, b + 4); }
  void i64(int64_t v) { uint8_t b[8]; memcpy(b, &v, 8); code.insert(code.end(), b, b + 8); }
  void rex(int reg, int rm) { code.push_back(uint8_t(0x48 | (reg >= 8) << 2 | (rm >= 8))); }
  void modrr(int reg, int rm) { code.push_back(uint8_t(0xC0 | (reg & 7) << 3 | (rm & 7))); }
  void alu(int ext, Gpr d, int32_t v) {
    rex(RAX, d);
    if (v >= -128 && v <= 127) { code.push_back(0x83); code.push_back(uint8_t(0xC0 | ext << 3 | (d & 7))); code.push_back(uint8_t(v)); }
    else { code.push_back(0x81); code.push_back(uint8_t(0xC0 | ext << 3 | (d & 7))); i32(v); }
  }
  void modrm(int reg, const Mem& m, int n = 1) {  // n: disp8 is scaled by n (EVEX)
    int rm = m.base & 7, mod;
    int32_t d = m.disp;
    bool d8 = d % n == 0 && d / n >= -128 && d / n <= 127;
    mod = d == 0 && rm != 5 ? 0 : d8 ? 1 : 2;
    code.push_back(uint8_t(mod << 6 | (reg & 7) << 3 | rm));
    if (rm == 4) code.push_back(0x24);
    if (mod == 1) code.push_back(uint8_t(d / n));
    if (mod == 2) i32(d);
  }
  void prefix(int map, int pp, int w, int reg, int vvvv, bool x, bool b, int vl, bool bc, int k, bool z) {
    code.push_back(0x62);
    code.push_back(uint8_t((reg & 8 ? 0 : 0x80) | (x ? 0 : 0x40) | (b ? 0 : 0x20) | (reg & 16 ? 0 : 0x10) | map));
    code.push_back(uint8_t(w << 7 | (~vvvv & 15) << 3 | 4 | pp));
    code.push_back(uint8_t((z ? 0x80 : 0) | (vl == 64 ? 0x40 : vl == 32 ? 0x20 : 0) | (bc ? 0x10 : 0) | (vvvv & 16 ? 0 : 8) | k));
  }
  void ev(int map, int pp, int w, int o, int reg, int vvvv, int rm, int imm = -1, int k = 0, bool z = false) {
    prefix(map, pp, w, reg, vvvv, rm & 16, rm & 8, vl_, false, k, z);
    code.push_back(uint8_t(o)); modrr(reg, rm);
    if (imm >= 0) code.push_back(uint8_t(imm));
  }
  void ev(int map, int pp, int w, int o, int reg, int vvvv, Mem m, int n, int k = 0, bool z = false, int imm = -1) {
    prefix(map, pp, w, reg, vvvv, false, m.base & 8, vl_, m.bcast, k, z);
    code.push_back(uint8_t(o)); modrm(reg, m, n);
    if (imm >= 0) code.push_back(uint8_t(imm));
  }
 public:
  void bcast_elt(int d, Mem m) { m.bcast = false; ev(2, 1, dbl_, dbl_ ? 0x19 : 0x18, d, 0, m, dbl_ ? 8 : 4); }  // vbroadcastss / vbroadcastsd
};

}  // namespace gw::fft
