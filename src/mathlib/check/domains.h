// domains.h - where the relative error bounds of functions.def apply, and which functions are monotone.
//
// The CUDA C++ Programming Guide restricts some bounds. lgamma has zeros between -10.001 and -2.264, next to which no relative bound can hold for a function of
// this kind; Bessel functions of the first and second kind have a bound in ulp for |x| < 8; beyond, an absolute error is enough, again because of the zeros.
#pragma once
#include <cmath>
#include <string_view>

namespace gw::mathlib::check {

inline bool has_prefix(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
inline bool is_bessel_jy(std::string_view name) { return name.size() >= 2 && (name[0] == 'j' || name[0] == 'y') && (name[1] == '0' || name[1] == '1' || name[1] == 'n'); }

// Whether the bound in ulp applies to f(x). Elsewhere the error is measured against absolute_bound().
inline bool relative_bound_applies(std::string_view name, double x) {
  if (has_prefix(name, "lgamma")) return !(x > -10.001 && x < -2.264);
  if (is_bessel_jy(name)) return !(std::fabs(x) >= 8);
  return true;
}
inline double absolute_bound(std::string_view name) { return name.back() == 'f' ? 2.2e-6 : 5e-12; }

// +1: never decreasing, -1: never increasing, 0: neither on the whole range. Unary functions of one float.
struct Direction { std::string_view name; int sign; };
inline constexpr Direction kDirections[] = {
    {"expf", 1},   {"exp2f", 1},  {"exp10f", 1}, {"expm1f", 1},  {"logf", 1},    {"log2f", 1},      {"log10f", 1},   {"log1pf", 1},        {"asinf", 1},
    {"acosf", -1}, {"atanf", 1},  {"sinhf", 1},  {"tanhf", 1},   {"asinhf", 1},  {"acoshf", 1},     {"atanhf", 1},   {"sqrtf", 1},         {"rsqrtf", -1},
    {"cbrtf", 1},  {"erff", 1},   {"erfcf", -1}, {"erfcxf", -1}, {"erfinvf", 1}, {"erfcinvf", -1},  {"normcdff", 1}, {"normcdfinvf", 1},   {"cyl_bessel_i1f", 1},
    {"roundf", 1}, {"rintf", 1},  {"floorf", 1}, {"ceilf", 1},   {"truncf", 1},  {"nearbyintf", 1}};
inline int direction(std::string_view name) {
  for (const Direction& d : kDirections) if (d.name == name) return d.sign;
  return 0;
}

}  // namespace gw::mathlib::check
