// program_code.h - the instructions of a Program (program.h). Private to lift. Only plain data: this header is also included by files that are compiled for a
// higher instruction set, see base/cpu.h.
#pragma once
#include <stdint.h>

namespace gw::lift {

enum { kBlock = 512, kPadded = kBlock + 16 };  // lanes per block, and per register

// Every register holds kPadded 32-bit lanes: floats, integers modulo 2^32, or masks (0 or ~0).
enum class Code : uint8_t {
  Const,                                   // bits; the register is filled once
  Outer,                                   // the value of outer symbol number `aux`; filled by bind()
  Input,                                   // caller's array number `aux`
  Load,                                    // from base + index * step, `bytes` wide
  LoadAt,                                  // from base + polynomial
  Floor,                                   // floor(polynomial / step), step > 0
  PolyInt, PolyAtLeastZero, PolyIsZero, PolyFloat,
  Compare,                                 // aux: LLVM predicate bits: 1 equal, 2 greater, 4 less, 8 unordered
  Select, And, Or, Not,
  FAdd, FSub, FMul, FDiv, FMin, FMax, Fma, FNeg, FAbs, Sqrt,
  IMin, IMax, UMin, UMax, IShl, ILShr, IAShr, IXor,
};

// coefficient * index^power * registers, computed in 64 bits.
struct Term {
  int64_t coefficient;
  int32_t reg[4];                          // -1: none
  bool zero_extend[4];
  int32_t power;
};
struct Instruction {
  Code code;
  bool sign_extend;                        // of narrow loads
  uint8_t bytes;                           // of loads
  int32_t a, b, c;                         // operand registers
  int32_t aux;
  uint32_t bits;                           // Const
  int64_t k;                               // constant term of the polynomial, or of the address
  int64_t step;
  uint32_t first_term, terms;
};
struct BlockArgs {
  const Instruction* code;
  const Term* terms;
  uint32_t length;
  float* registers;                        // kPadded lanes each
  const float** value;                     // per instruction: where its lanes are
  const char* const* base;                 // per instruction: address of loads, without index * step
  const float* const* inputs;
};
// Runs the program for index first, first + stride, .. (n <= kBlock of them). Lanes from n up to the next multiple of 16 are unspecified; nothing past the last
// index is read from memory.
void run_block_baseline(const BlockArgs& p, int64_t first, int64_t stride, int n);
void run_block_avx512(const BlockArgs& p, int64_t first, int64_t stride, int n);

}  // namespace gw::lift
