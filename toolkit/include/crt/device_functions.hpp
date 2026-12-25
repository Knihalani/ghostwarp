#pragma once
#define __GW_D static __inline__ __attribute__((always_inline)) __attribute__((device))
__GW_D int mulhi(int a, int b) { return __mulhi(a, b); }
__GW_D unsigned mulhi(unsigned a, unsigned b) { return __umulhi(a, b); }
__GW_D long long mulhi(long long a, long long b) { return __mul64hi(a, b); }
__GW_D unsigned long long mulhi(unsigned long long a, unsigned long long b) { return __umul64hi(a, b); }
__GW_D int mul24(int a, int b) { return __mul24(a, b); }
__GW_D unsigned umul24(unsigned a, unsigned b) { return __umul24(a, b); }
__GW_D float saturate(float a) { return __saturatef(a); }
__GW_D float int_as_float(int a) { return __int_as_float(a); }
__GW_D int float_as_int(float a) { return __float_as_int(a); }
__GW_D unsigned float_as_uint(float a) { return __float_as_uint(a); }
__GW_D float uint_as_float(unsigned a) { return __uint_as_float(a); }
#undef __GW_D
