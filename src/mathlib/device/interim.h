// interim.h - functions that run one lane at a time through the C library or a long double formula (host_paths.cpp): correct and slow. Bessel functions, and the fp64
// versions of gamma.
#pragma once
#include "mathlib/device/ops.h"

namespace gwm {

#define GWM_INTERIM1(T, name) \
  GWM_HOST_PATH1(T, host_##name, T) \
  GWM_INLINE T name(T x) { return or_host_##name(true, x, x); }
#define GWM_INTERIM2(T, name, A, B) \
  GWM_HOST_PATH2(T, host_##name, A, B) \
  GWM_INLINE T name(A x, B y) { return or_host_##name(true, T(0), x, y); }

#define GWM_INTERIM_LIST1(F) \
  F(float, j0f) F(float, j1f) F(float, y0f) F(float, y1f) F(float, cyl_bessel_i0f) F(float, cyl_bessel_i1f) \
  F(double, tgamma) F(double, lgamma) \
  F(double, j0) F(double, j1) F(double, y0) F(double, y1) F(double, cyl_bessel_i0) F(double, cyl_bessel_i1)
#define GWM_INTERIM_LIST2(F) \
  F(float, jnf, int32_t, float) F(float, ynf, int32_t, float) F(double, jn, int32_t, double) F(double, yn, int32_t, double)

GWM_INTERIM_LIST1(GWM_INTERIM1)
GWM_INTERIM_LIST2(GWM_INTERIM2)

}  // namespace gwm
