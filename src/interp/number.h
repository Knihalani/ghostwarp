// number.h - floating-point formats, rounding and flushing for the interpreter.
//
// Arithmetic runs on the SSE unit under the caller's MXCSR. Directed rounding switches the rounding bits of MXCSR for one operation. Conversions to
// narrower formats, which x86 has only in part, go through one routine that rounds an exact value once, to any format and in any mode.
#pragma once
#include <immintrin.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>

#include "ptx/ast.h"

namespace gw::interp {

using ptx::Rounding;

struct Half { uint16_t bits; };      // f16 and bf16 have no C++ type here: they are read, computed on as float, and written
struct Bfloat { uint16_t bits; };

template <class T> struct Format;
template <> struct Format<Half> { using Bits = uint16_t; static constexpr int kMantissa = 10, kExponent = 5; };
template <> struct Format<Bfloat> { using Bits = uint16_t; static constexpr int kMantissa = 7, kExponent = 8; };
template <> struct Format<float> { using Bits = uint32_t; static constexpr int kMantissa = 23, kExponent = 8; };
template <> struct Format<double> { using Bits = uint64_t; static constexpr int kMantissa = 52, kExponent = 11; };

template <class T> auto bits_of(T v) { return std::bit_cast<typename Format<T>::Bits>(v); }
template <class T> inline constexpr int kExponentMask = (1 << Format<T>::kExponent) - 1;

// Exact.
inline float widen(Bfloat v) { return std::bit_cast<float>(uint32_t(v.bits) << 16); }
inline float widen(Half v) {
  const uint32_t sign = uint32_t(v.bits & 0x8000) << 16, exponent = v.bits >> 10 & 31, mantissa = v.bits & 0x3ff;
  if (exponent == 31) return std::bit_cast<float>(sign | 0x7f800000 | mantissa << 13);
  if (exponent) return std::bit_cast<float>(sign | (exponent + 112) << 23 | mantissa << 13);
  const float magnitude = float(mantissa) * 0x1p-24f;
  return sign ? -magnitude : magnitude;
}
inline float widen(float v) { return v; }
inline double widen(double v) { return v; }

// The nearest T to v in the given direction. v must be exact, or rounded to odd with at least two bits more than T.
template <class T> T round_to(double v, Rounding mode) {
  if constexpr (std::is_same_v<T, double>) {
    return v;
  } else {
    using F = Format<T>;
    using Bits = typename F::Bits;
    constexpr int kBias = kExponentMask<T> / 2;
    const Bits sign = Bits(Bits(std::signbit(v)) << (F::kMantissa + F::kExponent));
    const Bits infinity = Bits(Bits(kExponentMask<T>) << F::kMantissa);
    if (v != v) return std::bit_cast<T>(Bits(infinity | Bits(1) << (F::kMantissa - 1)));
    const double magnitude = std::fabs(v);
    if (magnitude == 0) return std::bit_cast<T>(sign);
    if (std::isinf(magnitude)) return std::bit_cast<T>(Bits(sign | infinity));

    // Count in units of the last place of the result: exact, a power of two apart.
    const int exponent = std::max(std::ilogb(magnitude), 1 - kBias);
    const double units = std::scalbn(magnitude, F::kMantissa - exponent);
    double whole = std::floor(units);
    const double rest = units - whole;
    const bool up = mode == Rounding::Zero   ? false
                    : mode == Rounding::Down ? sign && rest > 0
                    : mode == Rounding::Up   ? !sign && rest > 0
                                             : rest > 0.5 || (rest == 0.5 && std::fmod(whole, 2) == 1);
    whole += up;
    // Subnormal numbers have the exponent field 0 and no implicit bit; a carry out of the mantissa increments the exponent by itself.
    const uint64_t field = (uint64_t(exponent + kBias) << F::kMantissa) + uint64_t(whole) - (uint64_t(1) << F::kMantissa);
    if (field < infinity) return std::bit_cast<T>(Bits(sign | Bits(field)));
    const bool to_infinity = mode == Rounding::Zero ? false : mode == Rounding::Down ? bool(sign) : mode == Rounding::Up ? !sign : true;
    return std::bit_cast<T>(Bits(sign | Bits(infinity - !to_infinity)));
  }
}

// Subnormal numbers become zeros of the same sign.
template <class T> T flush(T v) {
  const auto b = bits_of(v);
  if (b >> Format<T>::kMantissa & typename Format<T>::Bits(kExponentMask<T>)) return v;
  return std::bit_cast<T>(typename Format<T>::Bits(b >> (sizeof(T) * 8 - 1) << (sizeof(T) * 8 - 1)));
}

// Rounds what happens in its lifetime. opaque() keeps the compiler from moving or folding the operation in between.
class RoundingScope {
 public:
  explicit RoundingScope(Rounding mode) : saved_(_mm_getcsr()) {
    const unsigned rc = mode == Rounding::Down ? _MM_ROUND_DOWN : mode == Rounding::Up ? _MM_ROUND_UP
                        : mode == Rounding::Zero ? _MM_ROUND_TOWARD_ZERO : _MM_ROUND_NEAREST;
    _mm_setcsr((saved_ & ~unsigned(_MM_ROUND_MASK)) | rc);
  }
  ~RoundingScope() { _mm_setcsr(saved_); }
  RoundingScope(const RoundingScope&) = delete;
  RoundingScope& operator=(const RoundingScope&) = delete;

 private:
  const unsigned saved_;
};
template <class T> T opaque(T v) {
  asm volatile("" : "+x"(v));
  return v;
}

// a + b rounded to odd: if the sum is inexact its last bit is 1, so that rounding it again to a narrower format gives the correctly rounded sum.
inline double add_to_odd(double a, double b) {
  const double sum = opaque(a + b);
  if (!std::isfinite(sum)) return sum;
  const double b_part = opaque(sum - a);
  const double error = opaque(a - opaque(sum - b_part)) + opaque(b - b_part);
  const uint64_t bits = bits_of(sum);
  if (error == 0 || bits & 1) return sum;
  return std::bit_cast<double>((error > 0) == (sum > 0) ? bits + 1 : bits - 1);
}

}  // namespace gw::interp
