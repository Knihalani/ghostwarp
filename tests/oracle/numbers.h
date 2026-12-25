// numbers.h - bits, integers and correctly rounded floating point for the reference interpreter.
#pragma once
#include <cstring>

#include "ptx.h"

namespace gwref {

// x87 extended precision holds every f16, bf16, f32, f64 and every 64-bit integer exactly.
using Real = long double;

template <class To, class From>
To bit_cast_partial(From from) {
  To to{};
  std::memcpy(&to, &from, sizeof(To) < sizeof(From) ? sizeof(To) : sizeof(From));
  return to;
}

inline uint64_t low_mask(unsigned bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }

inline int64_t sign_extend(uint64_t v, unsigned bits) {
  if (bits >= 64) return int64_t(v);
  uint64_t sign = 1ull << (bits - 1);
  v &= low_mask(bits);
  return int64_t((v ^ sign) - sign);
}

// Sets the rounding mode of the host for the lifetime of the object.
class ScopedRounding {
 public:
  explicit ScopedRounding(Rounding r);
  ~ScopedRounding();
  ScopedRounding(const ScopedRounding&) = delete;

 private:
  int saved_;
};

Real decode(uint64_t bits, Type t);           // one lane of a float type; any NaN becomes a quiet NaN
uint64_t encode(Real x, Type t);              // x must be representable, see round_to
Real round_to(Real x, Type t, Rounding r);    // correctly rounded, once
Real round_to_integral(Real x, Rounding r);   // keeps the sign of zero
Real flush_subnormal(Real x, Type t);         // .ftz: sign-preserving zero

enum class Arith : uint8_t { Add, Sub, Mul, Div, Sqrt, Fma };
// The exact result rounded once to type t. Unused operands are ignored.
Real arithmetic(Arith op, Real a, Real b, Real c, Type t, Rounding r);

Real float_min(Real a, Real b);               // a NaN operand loses; -0 < +0
Real float_max(Real a, Real b);

}  // namespace gwref
