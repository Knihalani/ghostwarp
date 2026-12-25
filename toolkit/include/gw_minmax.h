#pragma once
/* ::min/::max overloads of math_functions.h; (int,int) is device-only in clang's header + host version in host_runtime.h */
#define __GW_HD static __inline__ __attribute__((always_inline)) __attribute__((host)) __attribute__((device))
#define __GW_MM(T, A, B)                                        \
  __GW_HD T max(A a, B b) { return (T)a > (T)b ? (T)a : (T)b; } \
  __GW_HD T min(A a, B b) { return (T)a < (T)b ? (T)a : (T)b; }
__GW_MM(unsigned, unsigned, unsigned)
__GW_MM(unsigned, int, unsigned) __GW_MM(unsigned, unsigned, int) __GW_MM(long, long, long) __GW_MM(unsigned long, unsigned long, unsigned long)
    __GW_MM(unsigned long, long, unsigned long) __GW_MM(unsigned long, unsigned long, long) __GW_MM(long long, long long, long long)
        __GW_MM(unsigned long long, unsigned long long, unsigned long long) __GW_MM(unsigned long long, long long, unsigned long long)
            __GW_MM(unsigned long long, unsigned long long, long long)
#undef __GW_MM
#define __GW_MF(T, A, B, S)                                         \
  __GW_HD T max(A a, B b) { return __builtin_fmax##S((T)a, (T)b); } \
  __GW_HD T min(A a, B b) { return __builtin_fmin##S((T)a, (T)b); }
                __GW_MF(float, float, float, f) __GW_MF(double, double, double, ) __GW_MF(double, float, double, ) __GW_MF(double, double, float, )
#undef __GW_MF
#undef __GW_HD
