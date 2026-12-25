// signature.h - argument and result types of the math functions. mathlib.h says "types from the name"; this is the table behind that sentence.
//
// All arguments and results have the function's own type (FunctionInfo::ty) except:
//   int32 argument    ldexp(T, int) scalbn(T, int) powi(T, int) jn(int, T) yn(int, T)
//   int32 result      frexp_exp ilogb remquo_quo
//   int64 result      llround
// In vector versions such an argument or result is <lanes x i32> or <lanes x i64>. In eval(), every argument occupies one element of FunctionInfo::ty (an int32 lies in
// its first four bytes). An int32 result of a double function is sign-extended to eight bytes. llroundf writes eight bytes: more than an element.
#pragma once
#include "mathlib/mathlib.h"

namespace gw::mathlib {

enum class Kind : uint8_t { Real, I32, I64 };
struct Signature {
  uint8_t args = 0, results = 0;
  Kind arg[4] = {Kind::Real, Kind::Real, Kind::Real, Kind::Real};
  Kind result = Kind::Real;                 // of every result
};
Signature signature(const FunctionInfo& f);  // f: an element of functions()
bool has_approx_version(const FunctionInfo& f);  // for Isa::Avx512Base and above
constexpr Ty type_of(Kind k, Ty real) { return k == Kind::Real ? real : k == Kind::I32 ? Ty::I32 : Ty::I64; }

}  // namespace gw::mathlib
