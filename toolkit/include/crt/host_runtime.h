#pragma once
/* host functions the wrapper's float overloads call (rsqrt(float) -> rsqrtf ...) and that CUDA offers on the host */
#include <cmath>
#define __GW_H static __inline__ __host__
__GW_H float rsqrtf(float a) { return 1.0f / __builtin_sqrtf(a); }
__GW_H double rsqrt(double a) { return 1.0 / __builtin_sqrt(a); }
__GW_H float rcbrtf(float a) { return (float)(1.0 / __builtin_cbrt((double)a)); }
__GW_H double rcbrt(double a) { return 1.0 / __builtin_cbrt(a); }
__GW_H double __gw_sinpi(double a) {
  double r = a - 2.0 * __builtin_rint(0.5 * a);
  if (r > 0.5)
    r = 1.0 - r;
  else if (r < -0.5)
    r = -1.0 - r;
  return __builtin_sin(r * 3.14159265358979323846);
}
__GW_H double __gw_cospi(double a) {
  double r = __builtin_fabs(a - 2.0 * __builtin_rint(0.5 * a));
  return r > 0.75   ? -__builtin_cos((1.0 - r) * 3.14159265358979323846)
         : r > 0.25 ? __builtin_sin((0.5 - r) * 3.14159265358979323846)
                    : __builtin_cos(r * 3.14159265358979323846);
}
__GW_H double sinpi(double a) { return __gw_sinpi(a); }
__GW_H double cospi(double a) { return __gw_cospi(a); }
__GW_H float sinpif(float a) { return (float)__gw_sinpi(a); }
__GW_H float cospif(float a) { return (float)__gw_cospi(a); }
__GW_H void sincospif(float a, float *s, float *c) {
  *s = sinpif(a);
  *c = cospif(a);
}
__GW_H void sincospi(double a, double *s, double *c) {
  *s = sinpi(a);
  *c = cospi(a);
}
__GW_H double normcdf(double a) { return 0.5 * __builtin_erfc(-a * 0.70710678118654752440); }
__GW_H float normcdff(float a) { return (float)normcdf(a); }
__GW_H double erfinv(double y) {
  if (!(__builtin_fabs(y) < 1)) return y == 1 ? __builtin_inf() : y == -1 ? -__builtin_inf() : __builtin_nan("");
  double w = -__builtin_log((1 - y) * (1 + y)), x = w < 5 ? y * (0.886 + 0.23 * w * 0.5) : __builtin_copysign(__builtin_sqrt(w), y);
  for (int i = 0; i < 6; i++) {
    double e = __builtin_erf(x) - y;
    x -= e / (1.12837916709551257390 * __builtin_exp(-x * x) - x * e);
  }
  return x;
}
__GW_H double erfcinv(double y) {
  return y < 0.0625 ? ({
    double x = __builtin_sqrt(-__builtin_log(y));
    for (int i = 0; i < 12; i++) {
      double e = __builtin_erfc(x) - y;
      x += e / (1.12837916709551257390 * __builtin_exp(-x * x) - x * e);
    }
    x;
  })
                    : erfinv(1.0 - y);
}
__GW_H float erfinvf(float a) { return (float)erfinv(a); }
__GW_H float erfcinvf(float a) { return (float)erfcinv(a); }
__GW_H double normcdfinv(double a) { return -1.41421356237309504880 * erfcinv(2.0 * a); }
__GW_H float normcdfinvf(float a) { return (float)normcdfinv(a); }
__GW_H double erfcx(double a) {
  if (a < 25) return __builtin_exp(a * a) * __builtin_erfc(a);
  double r = 1 / (a * a);
  return 0.56418958354775628695 / a * (1 - 0.5 * r * (1 - 1.5 * r));
}
__GW_H float erfcxf(float a) { return (float)erfcx(a); }
__GW_H int max(int a, int b) { return a > b ? a : b; }
__GW_H int min(int a, int b) { return a < b ? a : b; }
#undef __GW_H
