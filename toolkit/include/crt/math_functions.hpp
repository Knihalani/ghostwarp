#if defined(__CUDACC__) && !defined(__CUDABE__) && !defined(__GW_MATH_FUNCTIONS_HPP__)
#define __GW_MATH_FUNCTIONS_HPP__
/* device overloads that clang's __clang_cuda_{math,cmath}.h do not provide */
#define __GW_D static __inline__ __attribute__((always_inline)) __attribute__((device))
__GW_D float rsqrt(float a) { return rsqrtf(a); }
__GW_D float rcbrt(float a) { return rcbrtf(a); }
__GW_D float sinpi(float a) { return sinpif(a); }
__GW_D float cospi(float a) { return cospif(a); }
__GW_D void sincospi(float a, float *s, float *c) { sincospif(a, s, c); }
__GW_D void sincos(float a, float *s, float *c) { sincosf(a, s, c); }
__GW_D float exp10(float a) { return exp10f(a); }
__GW_D float erfinv(float a) { return erfinvf(a); }
__GW_D float erfcinv(float a) { return erfcinvf(a); }
__GW_D float normcdf(float a) { return normcdff(a); }
__GW_D float normcdfinv(float a) { return normcdfinvf(a); }
__GW_D float erfcx(float a) { return erfcxf(a); }
__GW_D float copysign(float a, float b) { return copysignf(a, b); }
__GW_D float fdivide(float a, float b) { return fdividef(a, b); }
/* float overloads that clang only declares; std::round(float) and the like come here too */
__GW_D float acosh(float a) { return acoshf(a); }
__GW_D float asinh(float a) { return asinhf(a); }
__GW_D float atanh(float a) { return atanhf(a); }
__GW_D float cbrt(float a) { return cbrtf(a); }
__GW_D float erf(float a) { return erff(a); }
__GW_D float erfc(float a) { return erfcf(a); }
__GW_D float exp2(float a) { return exp2f(a); }
__GW_D float expm1(float a) { return expm1f(a); }
__GW_D float fdim(float a, float b) { return fdimf(a, b); }
__GW_D float fma(float a, float b, float c) { return fmaf(a, b, c); }
__GW_D float fmax(float a, float b) { return fmaxf(a, b); }
__GW_D float fmin(float a, float b) { return fminf(a, b); }
__GW_D float hypot(float a, float b) { return hypotf(a, b); }
__GW_D int ilogb(float a) { return ilogbf(a); }
__GW_D float lgamma(float a) { return lgammaf(a); }
__GW_D long long llrint(float a) { return llrintf(a); }
__GW_D long long llround(float a) { return llroundf(a); }
__GW_D float log1p(float a) { return log1pf(a); }
__GW_D float log2(float a) { return log2f(a); }
__GW_D float logb(float a) { return logbf(a); }
__GW_D long lrint(float a) { return lrintf(a); }
__GW_D long lround(float a) { return lroundf(a); }
__GW_D float nearbyint(float a) { return nearbyintf(a); }
__GW_D float nextafter(float a, float b) { return nextafterf(a, b); }
__GW_D float remainder(float a, float b) { return remainderf(a, b); }
__GW_D float remquo(float a, float b, int *q) { return remquof(a, b, q); }
__GW_D float rint(float a) { return rintf(a); }
__GW_D float round(float a) { return roundf(a); }
__GW_D float scalbln(float a, long n) { return scalblnf(a, n); }
__GW_D float scalbn(float a, int n) { return scalbnf(a, n); }
__GW_D float tgamma(float a) { return tgammaf(a); }
__GW_D float trunc(float a) { return truncf(a); }
#undef __GW_D
#endif
