#include "mathlib/check/reference.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <iterator>

namespace gw::mathlib::check {
namespace {

using Wide = long double;
constexpr Wide kPi = 3.14159265358979323846264338327950288L;
constexpr Wide kSqrtPi = 1.77245385090551602729816748334114518L;
constexpr Wide kSqrt2 = 1.41421356237309504880168872420969808L;
constexpr Wide kNanL = NAN;

Wide sin_pi(Wide x) {
  const Wide r = std::remainder(x, 2.0L);  // exact
  const Wide a = std::fabs(r);
  const Wide y = a <= 0.25L ? std::sin(kPi * a) : a < 0.75L ? std::cos(kPi * (a - 0.5L)) : std::sin(kPi * (1.0L - a));
  return std::copysign(y, y == 0 ? x : r);
}
Wide cos_pi(Wide x) {
  const Wide a = std::fabs(std::remainder(x, 2.0L));
  return a <= 0.25L ? std::cos(kPi * a) : a < 0.75L ? std::sin(kPi * (0.5L - a)) : -std::cos(kPi * (1.0L - a));
}

// e^(x^2) erfc(x)
Wide erfcx(Wide x) {
  if (x < -100) return INFINITY;
  if (x < 12) {
    const Wide square = x * x, lost = std::fma(x, x, -square);
    return std::exp(square) * (1 + lost) * std::erfc(x);
  }
  Wide f = 0;                              // continued fraction
  for (int k = 60; k > 0; k--) f = k * 0.5L / (x + f);
  return 1 / (kSqrtPi * (x + f));
}
// y >= 0 with erfc(y) = q, 0 < q <= 1: Newton steps on the logarithm.
Wide inverse_erfc_upper(Wide q) {
  Wide y = q > 0.1L ? (1 - q) * 0.9L : std::sqrt(-std::log(q));
  for (int i = 0; i < 12; i++) {
    const Wide s = erfcx(y);               // erfc(y) = s e^(-y^2)
    const Wide step = (std::log(s / q) - y * y) * s * kSqrtPi * 0.5L;
    y += step;
    if (std::fabs(step) <= std::fabs(y) * 1e-18L) break;
  }
  return y;
}
Wide erfinv(Wide p) {
  const Wide a = std::fabs(p);
  if (!(a <= 1)) return kNanL;
  if (a == 1) return std::copysign(Wide(INFINITY), p);
  if (a > 0.5L) return std::copysign(inverse_erfc_upper(1 - a), p);
  Wide y = a * kSqrtPi / 2;
  if (a > 1e-10L) for (int i = 0; i < 6; i++) y -= (std::erf(y) - a) * std::exp(y * y) * kSqrtPi / 2;
  return std::copysign(y, p);
}
Wide erfcinv(Wide q) {
  if (!(q >= 0 && q <= 2)) return kNanL;
  if (q == 0) return INFINITY;
  if (q == 2) return -INFINITY;
  if (q > 0.5L && q < 1.5L) return erfinv(1 - q);  // exact argument
  return q <= 1 ? inverse_erfc_upper(q) : -inverse_erfc_upper(2 - q);
}
Wide normcdf(Wide x) { return std::erfc(-x / kSqrt2) / 2; }
Wide normcdfinv(Wide p) {
  if (std::fabs(p - 0.5L) < 0.25L) return kSqrt2 * erfinv(2 * p - 1);  // exact argument
  return -kSqrt2 * erfcinv(2 * p);
}

Wide bessel_i(int n, Wide x) {
  const Wide a = std::fabs(x);
  Wide sum;
  if (a < 45) {                            // power series, all terms positive
    Wide term = n ? a / 2 : 1;
    sum = term;
    for (int k = 1; k < 300 && term > sum * 1e-21L; k++) sum += term *= (a / 2) * (a / 2) / (Wide(k) * (k + n));
  } else if (std::isinf(a)) {
    sum = a;
  } else {                                 // asymptotic series
    Wide term = 1;
    sum = 1;
    for (int k = 1; k < 40 && std::fabs(term) > 1e-21L; k++) sum += term *= -(4.0L * n * n - (2.0L * k - 1) * (2 * k - 1)) / (k * 8 * a);
    const Wide half = std::exp(a / 2);
    sum = sum / std::sqrt(2 * kPi * a) * half * half;
  }
  return n && x < 0 ? -sum : sum;
}
Wide norm(Wide a, Wide b, Wide c, Wide d) { return std::hypot(std::hypot(a, b), std::hypot(c, d)); }
Wide lgamma_any(Wide x) { int sign; return lgammal_r(x, &sign); }
Wide low_quotient_bits(Wide x, Wide y) {
  if (!(std::isfinite(x) && y == y && y != 0)) return 0;
  int q;
  std::remquo(x, y, &q);
  return q < 0 ? -(-q & 7) : q & 7;
}
Wide saturating_llround(Wide x) {
  if (x != x || x <= -0x1p63L) return Wide(INT64_MIN);
  return x >= 0x1p63L ? Wide(INT64_MAX) : Wide(std::llround(x));
}
// Ignores a NaN next to a number; -0 is smaller than +0, as in PTX.
Wide smaller(Wide a, Wide b) { return a == b ? (std::signbit(a) ? a : b) : std::fmin(a, b); }
Wide fraction_only(Wide x) { int e; return std::frexp(x, &e); }
Wide exponent_only(Wide x) { int e = 0; std::frexp(x, &e); return x == 0 || !std::isfinite(x) ? 0 : e; }

// By base name: the name of the double version.
struct Row {
  std::string_view name;
  Wide (*f)(const Wide* a);
};
constexpr Row kRows[] = {
#define F1(name, e) {#name, [](const Wide* a) -> Wide { const Wide x = a[0]; return e; }},
#define F2(name, e) {#name, [](const Wide* a) -> Wide { const Wide x = a[0], y = a[1]; return e; }},
    F1(exp, std::exp(x)) F1(exp2, std::exp2(x)) F1(exp10, exp10l(x)) F1(expm1, std::expm1(x))
    F1(log, std::log(x)) F1(log2, std::log2(x)) F1(log10, std::log10(x)) F1(log1p, std::log1p(x))
    F2(pow, std::pow(x, y)) F2(powi, std::pow(x, y))
    F1(sin, std::sin(x)) F1(cos, std::cos(x)) F1(tan, std::tan(x)) F1(sinpi, sin_pi(x)) F1(cospi, cos_pi(x))
    F1(asin, std::asin(x)) F1(acos, std::acos(x)) F1(atan, std::atan(x)) F2(atan2, std::atan2(x, y))
    F1(sinh, std::sinh(x)) F1(cosh, std::cosh(x)) F1(tanh, std::tanh(x)) F1(asinh, std::asinh(x)) F1(acosh, std::acosh(x)) F1(atanh, std::atanh(x))
    F1(rcp, 1 / x) F1(sqrt, std::sqrt(x)) F1(rsqrt, 1 / std::sqrt(x)) F1(cbrt, std::cbrt(x)) F1(rcbrt, 1 / std::cbrt(x))
    F2(hypot, std::hypot(x, y)) F2(rhypot, 1 / std::hypot(x, y))
    {"norm3d", [](const Wide* a) -> Wide { return norm(a[0], a[1], a[2], 0); }}, {"rnorm3d", [](const Wide* a) -> Wide { return 1 / norm(a[0], a[1], a[2], 0); }},
    {"norm4d", [](const Wide* a) -> Wide { return norm(a[0], a[1], a[2], a[3]); }}, {"rnorm4d", [](const Wide* a) -> Wide { return 1 / norm(a[0], a[1], a[2], a[3]); }},
    F1(erf, std::erf(x)) F1(erfc, std::erfc(x)) F1(erfcx, erfcx(x)) F1(erfinv, erfinv(x)) F1(erfcinv, erfcinv(x))
    F1(normcdf, normcdf(x)) F1(normcdfinv, normcdfinv(x)) F1(tgamma, tgammal(x)) F1(lgamma, lgamma_any(x))
    F1(j0, j0l(x)) F1(j1, j1l(x)) F1(y0, x < 0 ? kNanL : y0l(x)) F1(y1, x < 0 ? kNanL : y1l(x))
    F2(jn, x < 0 ? kNanL : jnl(int(x), y)) F2(yn, x < 0 || y < 0 ? kNanL : ynl(int(x), y))
    F1(cyl_bessel_i0, bessel_i(0, x)) F1(cyl_bessel_i1, bessel_i(1, x))
    F2(fmod, std::fmod(x, y)) F2(remainder, std::remainder(x, y)) F2(remquo_quo, low_quotient_bits(x, y))
    F1(frexp_mant, fraction_only(x)) F1(frexp_exp, exponent_only(x)) F2(ldexp, std::ldexp(x, int(y))) F2(scalbn, std::ldexp(x, int(y)))
    F1(ilogb, std::ilogb(x)) F1(logb, std::logb(x)) F1(round, std::round(x)) F1(llround, saturating_llround(x))
    F1(rint, std::rint(x)) F1(nearbyint, std::rint(x)) F1(floor, std::floor(x)) F1(ceil, std::ceil(x)) F1(trunc, std::trunc(x))
    F1(fabs, std::fabs(x)) F2(copysign, std::copysign(x, y)) F2(fmin, smaller(x, y)) F2(fmax, -smaller(-x, -y))
    F2(fdim, x != x || y != y ? x + y : x > y ? x - y : 0)
#undef F1
#undef F2
};

const Row* find(const FunctionInfo& f) {
  std::string_view name = f.name;
  if (f.ty == Ty::F32) name.remove_suffix(1);
  for (const Row& r : kRows) if (r.name == name) return &r;
  return nullptr;
}

}  // namespace

bool has_reference(const FunctionInfo& f) {
  return f.name.starts_with("sincos") || f.name.starts_with("nextafter") || f.name == "fma" || f.name == "fmaf" || find(f);
}

long double reference(const FunctionInfo& f, const long double* args, int result) {
  if (f.name.starts_with("sincospi")) return result ? cos_pi(args[0]) : sin_pi(args[0]);
  if (f.name.starts_with("sincos")) return result ? std::cos(args[0]) : std::sin(args[0]);
  if (f.name == "nextafterf") return std::nextafter(float(args[0]), float(args[1]));
  if (f.name == "nextafter") return std::nextafter(double(args[0]), double(args[1]));
  if (f.name == "fmaf") return std::fma(float(args[0]), float(args[1]), float(args[2]));
  if (f.name == "fma") return std::fma(double(args[0]), double(args[1]), double(args[2]));
  const Row* r = find(f);
  return r ? r->f(args) : kNanL;
}

double ulp_error(Ty ty, double computed, long double exact) {
  constexpr double kWrong = 1e30;
  if (exact != exact || computed != computed) return exact != exact && computed != computed ? 0 : kWrong;
  const int digits = ty == Ty::F32 ? 24 : 53, min_exponent = ty == Ty::F32 ? -149 : -1074;
  const long double largest = ty == Ty::F32 ? (long double)FLT_MAX : (long double)DBL_MAX;
  if (std::isinf(computed) || std::isinf(exact)) {
    const bool same_sign = std::signbit(computed) == std::signbit(exact);
    if (std::isinf(computed) && std::isinf(exact)) return same_sign ? 0 : kWrong;
    if (std::isinf(exact)) return kWrong;
    // The first value that rounds to infinity is half an ulp above the largest number.
    const long double ulp = std::ldexp(1.0L, ty == Ty::F32 ? 104 : 971);
    return same_sign ? double(std::max(0.0L, (largest + ulp / 2 - std::fabs(exact)) / ulp)) : kWrong;
  }
  if (exact == 0 && computed == 0) return std::signbit(exact) == std::signbit(computed) ? 0 : kWrong;
  if (exact == 0) return std::fabs(computed) / std::ldexp(1.0, min_exponent);
  const int e = std::max(std::ilogb(exact) - (digits - 1), min_exponent);
  return double(std::fabs(std::ldexp((long double)computed - exact, -e)));
}

}  // namespace gw::mathlib::check
