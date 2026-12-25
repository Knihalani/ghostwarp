// reference.h - independent values of the math functions for tests and for mathcheck: the C library's long double functions where they exist, otherwise long double
// formulas. Slow. Accurate to a few units in the 64-bit mantissa, that is to about 0.005 ulp of double.
#pragma once
#include <string_view>

#include "mathlib/mathlib.h"

namespace gw::mathlib::check {

// The exact value of f, rounded to long double. Integer arguments and results are passed as numbers. `result`: 0, or 1 for the second result.
// NaN if there is no reference for this function; has_reference() tells.
long double reference(const FunctionInfo& f, const long double* args, int result = 0);
bool has_reference(const FunctionInfo& f);

// Error of `computed` (a float or double, according to ty) in units in the last place of `exact`. 0 if both are NaN, or infinite or zero with equal signs, or if an exact
// value beyond the largest number was rounded to infinity; huge if only one of them is special.
double ulp_error(Ty ty, double computed, long double exact);

}  // namespace gw::mathlib::check
