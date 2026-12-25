// program_block.h - the block interpreter, included by one file per instruction set. Plain loops that the compiler vectorises: everything has internal linkage.
#include <string.h>

#include "lift/program_code.h"

namespace gw::lift {
namespace {

using Lane = float __attribute__((may_alias, aligned(4)));
using Word = uint32_t __attribute__((may_alias, aligned(4)));
using SignedWord = int32_t __attribute__((may_alias, aligned(4)));

template <class T, class F>
inline __attribute__((always_inline)) void lanes(float* __restrict to, int n, F f) {
  T* d = reinterpret_cast<T*>(to);
  for (int i = 0; i < n; i++) d[i] = f(i);
}
inline Word bits_of_lane(float x) { Word b; memcpy(&b, &x, 4); return b; }
inline float lane_of_bits(uint32_t b) { float x; memcpy(&x, &b, 4); return x; }

// PTX minimum and maximum: a NaN operand loses, and -0 < +0.
inline float smaller(float x, float y) {
  const uint32_t equal = bits_of_lane(x) | bits_of_lane(y), other = x < y || y != y ? bits_of_lane(x) : bits_of_lane(y);
  return lane_of_bits(x == y ? equal : other);
}
inline float larger(float x, float y) {
  const uint32_t equal = bits_of_lane(x) & bits_of_lane(y), other = x > y || y != y ? bits_of_lane(x) : bits_of_lane(y);
  return lane_of_bits(x == y ? equal : other);
}

template <class T>
inline void widen(float* to, const char* from, int64_t step, int n) {
  if (step == int64_t(sizeof(T))) {
    typedef T Any __attribute__((may_alias, aligned(1)));
    const Any* s = reinterpret_cast<const Any*>(from);
    lanes<Word>(to, n, [=](int i) { return uint32_t(int32_t(s[i])); });
  } else {
    lanes<Word>(to, n, [=](int i) { T v; memcpy(&v, from + i * step, sizeof(T)); return uint32_t(int32_t(v)); });
  }
}
void load(const Instruction& o, float* to, const char* from, int64_t step, int n) {
  switch (o.bytes) {
    case 1: return o.sign_extend ? widen<int8_t>(to, from, step, n) : widen<uint8_t>(to, from, step, n);
    case 2: return o.sign_extend ? widen<int16_t>(to, from, step, n) : widen<uint16_t>(to, from, step, n);
    default: return widen<int32_t>(to, from, step, n);
  }
}
void polynomial(const BlockArgs& p, const Instruction& o, int64_t first, int64_t stride, int n, int64_t* __restrict sum) {
  int64_t product[kPadded];
  for (int i = 0; i < n; i++) sum[i] = o.k;
  for (uint32_t t = 0; t < o.terms; t++) {
    const Term& term = p.terms[o.first_term + t];
    for (int i = 0; i < n; i++) product[i] = term.coefficient;
    for (int k = 0; k < term.power; k++)
      for (int i = 0; i < n; i++) product[i] *= first + i * stride;
    for (int k = 0; k < 4 && term.reg[k] >= 0; k++) {
      const Word* x = reinterpret_cast<const Word*>(p.value[term.reg[k]]);
      if (term.zero_extend[k]) for (int i = 0; i < n; i++) product[i] *= int64_t(x[i]);
      else for (int i = 0; i < n; i++) product[i] *= int64_t(int32_t(x[i]));
    }
    for (int i = 0; i < n; i++) sum[i] += product[i];
  }
}

void run(const BlockArgs& p, int64_t first, int64_t stride, int n) {
  const int whole = (n + 15) & ~15;  // registers have room for it
  int64_t sum[kPadded];
  for (uint32_t q = 0; q < p.length; q++) {
    const Instruction& o = p.code[q];
    float* d = p.registers + size_t(q) * kPadded;
    const float *a = o.a >= 0 ? p.value[o.a] : nullptr, *b = o.b >= 0 ? p.value[o.b] : nullptr, *c = o.c >= 0 ? p.value[o.c] : nullptr;
    const Word *ia = reinterpret_cast<const Word*>(a), *ib = reinterpret_cast<const Word*>(b);
    const SignedWord *sa = reinterpret_cast<const SignedWord*>(a), *sb = reinterpret_cast<const SignedWord*>(b);
    // Operands may be memory of the caller or of the program: only whole vectors of them may be read beyond n, and those are never handed out unless n is whole.
    switch (o.code) {
      case Code::Const: case Code::Outer: break;
      case Code::Input:
        if (n == whole) p.value[q] = p.inputs[o.aux];
        else memcpy(d, p.inputs[o.aux], size_t(n) * 4), p.value[q] = d;
        break;
      case Code::Load: {
        const char* from = p.base[q] + first * o.step;
        const int64_t step = o.step * stride;
        const bool plain = o.bytes == 4 && step == 4;
        if (plain && n == whole && (reinterpret_cast<uintptr_t>(from) & 3) == 0) p.value[q] = reinterpret_cast<const float*>(from);  // no copy
        else if (plain) memcpy(d, from, size_t(n) * 4), p.value[q] = d;
        else load(o, d, from, step, n), p.value[q] = d;
        break;
      }
      case Code::LoadAt:
        polynomial(p, o, first, stride, n, sum);
        for (int i = 0; i < n; i++) load(o, d + i, p.base[q] + sum[i], 0, 1);
        break;
      case Code::Floor:
        polynomial(p, o, first, stride, n, sum);
        if ((o.step & (o.step - 1)) == 0) lanes<Word>(d, n, [&, s = __builtin_ctzll(uint64_t(o.step))](int i) { return uint32_t(sum[i] >> s); });
        else lanes<Word>(d, n, [&](int i) { return uint32_t(sum[i] >= 0 ? sum[i] / o.step : -((-sum[i] + o.step - 1) / o.step)); });
        break;
      case Code::PolyInt: polynomial(p, o, first, stride, n, sum); lanes<Word>(d, n, [&](int i) { return uint32_t(sum[i]); }); break;
      case Code::PolyAtLeastZero: polynomial(p, o, first, stride, n, sum); lanes<Word>(d, n, [&](int i) { return sum[i] >= 0 ? ~0u : 0u; }); break;
      case Code::PolyIsZero: polynomial(p, o, first, stride, n, sum); lanes<Word>(d, n, [&](int i) { return sum[i] == 0 ? ~0u : 0u; }); break;
      case Code::PolyFloat: polynomial(p, o, first, stride, n, sum); lanes<Lane>(d, n, [&](int i) { return float(sum[i]); }); break;
      case Code::Compare: {
        const uint32_t equal = o.aux & 1 ? ~0u : 0, greater = o.aux & 2 ? ~0u : 0, less = o.aux & 4 ? ~0u : 0, unordered = o.aux & 8 ? ~0u : 0;
        lanes<Word>(d, whole, [=](int i) { return a[i] == b[i] ? equal : a[i] > b[i] ? greater : a[i] < b[i] ? less : unordered; });
        break;
      }
      case Code::Select: { const Word* ic = reinterpret_cast<const Word*>(c); lanes<Word>(d, whole, [=](int i) { return ia[i] ? ib[i] : ic[i]; }); break; }
      case Code::And: lanes<Word>(d, whole, [=](int i) { return ia[i] & ib[i]; }); break;
      case Code::Or: lanes<Word>(d, whole, [=](int i) { return ia[i] | ib[i]; }); break;
      case Code::IXor: lanes<Word>(d, whole, [=](int i) { return ia[i] ^ ib[i]; }); break;
      case Code::Not: lanes<Word>(d, whole, [=](int i) { return ~ia[i]; }); break;
      case Code::FAdd: lanes<Lane>(d, whole, [=](int i) { return a[i] + b[i]; }); break;
      case Code::FSub: lanes<Lane>(d, whole, [=](int i) { return a[i] - b[i]; }); break;
      case Code::FMul: lanes<Lane>(d, whole, [=](int i) { return a[i] * b[i]; }); break;
      case Code::FDiv: lanes<Lane>(d, whole, [=](int i) { return a[i] / b[i]; }); break;
      case Code::Fma: lanes<Lane>(d, whole, [=](int i) { return __builtin_fmaf(a[i], b[i], c[i]); }); break;
      case Code::FMin: lanes<Lane>(d, whole, [=](int i) { return smaller(a[i], b[i]); }); break;
      case Code::FMax: lanes<Lane>(d, whole, [=](int i) { return larger(a[i], b[i]); }); break;
      case Code::FNeg: lanes<Word>(d, whole, [=](int i) { return ia[i] ^ 0x80000000u; }); break;
      case Code::FAbs: lanes<Word>(d, whole, [=](int i) { return ia[i] & 0x7fffffffu; }); break;
      case Code::Sqrt: lanes<Lane>(d, whole, [=](int i) { return __builtin_sqrtf(a[i]); }); break;
      case Code::IMin: lanes<SignedWord>(d, whole, [=](int i) { return sa[i] < sb[i] ? sa[i] : sb[i]; }); break;
      case Code::IMax: lanes<SignedWord>(d, whole, [=](int i) { return sa[i] > sb[i] ? sa[i] : sb[i]; }); break;
      case Code::UMin: lanes<Word>(d, whole, [=](int i) { return ia[i] < ib[i] ? ia[i] : ib[i]; }); break;
      case Code::UMax: lanes<Word>(d, whole, [=](int i) { return ia[i] > ib[i] ? ia[i] : ib[i]; }); break;
      // Counts of 32 and more: what lowering makes of them, 0 or copies of the sign.
      case Code::IShl: lanes<Word>(d, whole, [=](int i) { return ib[i] < 32 ? ia[i] << (ib[i] & 31) : 0u; }); break;
      case Code::ILShr: lanes<Word>(d, whole, [=](int i) { return ib[i] < 32 ? ia[i] >> (ib[i] & 31) : 0u; }); break;
      case Code::IAShr: lanes<Word>(d, whole, [=](int i) { return uint32_t(sa[i] >> (ib[i] < 32 ? ib[i] : 31)); }); break;
    }
  }
}

}  // namespace
}  // namespace gw::lift
