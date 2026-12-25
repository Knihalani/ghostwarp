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
#undef __GW_D
#endif
