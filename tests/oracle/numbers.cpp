// Correct rounding by construction: the hardware rounds f32 and f64 operations itself, in the mode that ScopedRounding sets; everything else is
// computed exactly, or with the sticky bit kept, and rounded once.
#include "numbers.h"

#include <cfenv>
#include <cmath>

#include "planted_bugs.h"

#pragma STDC FENV_ACCESS ON

namespace gwref {

namespace {

struct Format {
  int precision;     // bits of the significand, the implicit one included
  int min_exponent;  // of a normal number
  int max_exponent;
};

Format format_of(Type t) {
  if (t.brain) return {8, -126, 127};
  if (t.bits == 16) return {11, -14, 15};
  if (t.bits == 32) return {24, -126, 127};
  return {53, -1022, 1023};
}

int exponent_of(Real x) {
  int e;
  frexpl(x, &e);
  return e - 1;
}

// The optimiser must not move or fold these: they depend on the rounding mode. `volatile` and `noinline` keep them where they are.
template <class F>
[[gnu::noinline]] F hw_add(F a, F b) {
  volatile F x = a, y = b;
  return x + y;
}
template <class F>
[[gnu::noinline]] F hw_mul(F a, F b) {
  volatile F x = a, y = b;
  return x * y;
}
template <class F>
[[gnu::noinline]] F hw_div(F a, F b) {
  volatile F x = a, y = b;
  return x / y;
}
[[gnu::noinline]] float hw_sqrt(float a) {
  volatile float x = a;
  return __builtin_sqrtf(x);
}
[[gnu::noinline]] double hw_sqrt(double a) {
  volatile double x = a;
  return __builtin_sqrt(x);
}
[[gnu::noinline]] float hw_fma(float a, float b, float c) {
  volatile float x = a, y = b, z = c;
  return fmaf(x, y, z);
}
[[gnu::noinline]] double hw_fma(double a, double b, double c) {
  volatile double x = a, y = b, z = c;
  return fma(x, y, z);
}
[[gnu::noinline]] Real hw_rint(Real a) {
  volatile Real x = a;
  return nearbyintl(x);
}

template <class F>
Real native(Arith op, Real a, Real b, Real c, Rounding r) {
  ScopedRounding mode(r);
  F x = F(a), y = F(b), z = F(c);
  switch (op) {
    case Arith::Add: return hw_add<F>(x, y);
    case Arith::Sub: return hw_add<F>(x, -y);
    case Arith::Mul: return hw_mul<F>(x, y);
    case Arith::Div: return hw_div<F>(x, y);
    case Arith::Sqrt: return hw_sqrt(x);
    case Arith::Fma:
      if (planted(Bug::SplitFma)) return hw_add<F>(hw_mul<F>(x, y), z);
      return hw_fma(x, y, z);
  }
  return 0;
}

// a * b + c in f64, rounded to odd: a second rounding to a narrower format is then correct.
double fma_to_odd(double a, double b, double c) {
  double down, up;
  {
    ScopedRounding mode(Rounding::Zero);
    down = hw_fma(a, b, c);
  }
  {
    ScopedRounding mode(Rounding::Up);
    up = hw_fma(a, b, c);
  }
  if (down == up || std::isnan(down) || std::isinf(down)) return down;
  return bit_cast_partial<double>(bit_cast_partial<uint64_t>(down) | 1);
}

float decode_f16(uint16_t h) {
  int exponent = h >> 10 & 31, fraction = h & 1023;
  float v = exponent == 31 ? (fraction ? NAN : INFINITY) : exponent ? ldexpf(float(1024 + fraction), exponent - 25) : ldexpf(float(fraction), -24);
  return h >> 15 ? -v : v;
}

uint16_t encode_f16(Real x) {
  if (std::isnan(x)) return 0x7fff;
  uint16_t sign = std::signbit(x) ? 0x8000 : 0;
  x = fabsl(x);
  if (std::isinf(x)) return sign | 0x7c00;
  if (x == 0) return sign;
  int e = exponent_of(x);
  if (e < -14) return sign | uint16_t(scalbnl(x, 24));
  return sign | uint16_t((e + 15) << 10) | uint16_t(scalbnl(x, 10 - e) - 1024);
}

}  // namespace

ScopedRounding::ScopedRounding(Rounding r) : saved_(fegetround()) {
  static constexpr int kModes[] = {FE_TONEAREST, FE_TOWARDZERO, FE_DOWNWARD, FE_UPWARD};
  fesetround(kModes[size_t(r)]);
}
ScopedRounding::~ScopedRounding() { fesetround(saved_); }

Real decode(uint64_t bits, Type t) {
  Real x;
  if (t.brain) x = bit_cast_partial<float>(uint32_t(bits & 0xffff) << 16);
  else if (t.bits == 16) x = decode_f16(uint16_t(bits));
  else if (t.bits == 32) x = bit_cast_partial<float>(uint32_t(bits));
  else x = bit_cast_partial<double>(bits);
  if (planted(Bug::Daz) && t.bits == 32) x = flush_subnormal(x, t);
  return x;
}

uint64_t encode(Real x, Type t) {
  if (t.brain) return std::isnan(x) ? 0x7fff : bit_cast_partial<uint32_t>(float(x)) >> 16;
  if (t.bits == 16) return encode_f16(x);
  if (t.bits == 32) return std::isnan(x) ? 0x7fffffff : bit_cast_partial<uint32_t>(float(x));
  return std::isnan(x) ? 0x7fffffffffffffffull : bit_cast_partial<uint64_t>(double(x));
}

Real round_to(Real x, Type t, Rounding r) {
  if (std::isnan(x) || std::isinf(x) || x == 0) return x;
  Format f = format_of(t);
  int lsb = std::max(exponent_of(x), f.min_exponent) - f.precision + 1;  // weight of the last bit
  Real y;
  {
    ScopedRounding mode(r);
    y = scalbnl(hw_rint(scalbnl(x, -lsb)), lsb);
  }
  if (y == 0) return copysignl(0, x);
  Real largest = scalbnl(2 - scalbnl(1, 1 - f.precision), f.max_exponent);
  if (fabsl(y) <= largest) return y;
  bool to_infinity = r == Rounding::Nearest || (r == Rounding::Up && x > 0) || (r == Rounding::Down && x < 0);
  return copysignl(to_infinity ? Real(INFINITY) : largest, x);
}

Real round_to_integral(Real x, Rounding r) {
  if (!std::isfinite(x)) return x;
  ScopedRounding mode(r);
  return copysignl(hw_rint(x), x);
}

Real flush_subnormal(Real x, Type t) {
  Real smallest = scalbnl(1, format_of(t).min_exponent);
  return x != 0 && fabsl(x) < smallest ? copysignl(0, x) : x;
}

Real arithmetic(Arith op, Real a, Real b, Real c, Type t, Rounding r) {
  if (t.bits == 64) return native<double>(op, a, b, c, r);
  if (t.bits == 32) return native<float>(op, a, b, c, r);
  // 16-bit formats. Products are exact in f64. Quotients and square roots of 11-bit operands that are not exact lie so far from every 11-bit
  // boundary that the rounding to f64 cannot cross or reach one.
  double x = double(a), y = double(b), z = double(c), v = 0;
  switch (op) {
    case Arith::Add: v = x == 0 || y == 0 ? x + y : fma_to_odd(1, x, y); break;
    case Arith::Sub: v = x == 0 || y == 0 ? x - y : fma_to_odd(1, x, -y); break;
    case Arith::Mul: v = x * y; break;
    case Arith::Div: v = x / y; break;
    case Arith::Sqrt: v = std::sqrt(x); break;
    case Arith::Fma: v = fma_to_odd(x, y, z); break;
  }
  return round_to(v, t, r);
}

Real float_min(Real a, Real b) {
  if (planted(Bug::MinMaxNan) && (std::isnan(a) || std::isnan(b))) return b;
  if (std::isnan(a)) return b;
  if (std::isnan(b)) return a;
  if (a == 0 && b == 0) return planted(Bug::MinMaxZero) ? b : std::signbit(a) ? a : b;
  return a < b ? a : b;
}

Real float_max(Real a, Real b) {
  if (planted(Bug::MinMaxNan) && (std::isnan(a) || std::isnan(b))) return b;
  if (std::isnan(a)) return b;
  if (std::isnan(b)) return a;
  if (a == 0 && b == 0) return planted(Bug::MinMaxZero) ? b : std::signbit(a) ? b : a;
  return a > b ? a : b;
}

}  // namespace gwref
