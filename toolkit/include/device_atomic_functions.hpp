#ifndef __GW_DEVICE_ATOMICS__
#define __GW_DEVICE_ATOMICS__
#define __GW_D static __inline__ __attribute__((always_inline)) __attribute__((device))
#define __GW_A2(NAME, T, FN) \
  __GW_D T NAME(T *p, T v) { return (T)FN(p, v); }
__GW_A2(atomicAdd, int, __iAtomicAdd)
__GW_A2(atomicAdd, unsigned, __uAtomicAdd) __GW_A2(atomicAdd, unsigned long long, __ullAtomicAdd) __GW_A2(atomicAdd, float, __fAtomicAdd)
    __GW_A2(atomicAdd, double, __dAtomicAdd) __GW_D long long atomicAdd(long long *p, long long v) {
  return (long long)__ullAtomicAdd((unsigned long long *)p, (unsigned long long)v);
}
__GW_D unsigned long atomicAdd(unsigned long *p, unsigned long v) { return (unsigned long)__ullAtomicAdd((unsigned long long *)p, v); }
__GW_D int atomicSub(int *p, int v) { return __iAtomicAdd(p, (int)-(unsigned)v); }
__GW_D unsigned atomicSub(unsigned *p, unsigned v) { return __uAtomicAdd(p, -v); }
__GW_A2(atomicExch, int, __iAtomicExch)
__GW_A2(atomicExch, unsigned, __uAtomicExch) __GW_A2(atomicExch, unsigned long long, __ullAtomicExch) __GW_A2(atomicExch, float, __fAtomicExch)
    __GW_A2(atomicMin, int, __iAtomicMin) __GW_A2(atomicMin, unsigned, __uAtomicMin) __GW_A2(atomicMin, unsigned long long, __ullAtomicMin)
        __GW_A2(atomicMin, long long, __illAtomicMin) __GW_A2(atomicMax, int, __iAtomicMax) __GW_A2(atomicMax, unsigned, __uAtomicMax)
            __GW_A2(atomicMax, unsigned long long, __ullAtomicMax) __GW_A2(atomicMax, long long, __illAtomicMax)
                __GW_A2(atomicInc, unsigned, __uAtomicInc) __GW_A2(atomicDec, unsigned, __uAtomicDec) __GW_A2(atomicAnd, int, __iAtomicAnd)
                    __GW_A2(atomicAnd, unsigned, __uAtomicAnd) __GW_A2(atomicAnd, unsigned long long, __ullAtomicAnd)
                        __GW_A2(atomicOr, int, __iAtomicOr) __GW_A2(atomicOr, unsigned, __uAtomicOr)
                            __GW_A2(atomicOr, unsigned long long, __ullAtomicOr) __GW_A2(atomicXor, int, __iAtomicXor)
                                __GW_A2(atomicXor, unsigned, __uAtomicXor) __GW_A2(atomicXor, unsigned long long, __ullAtomicXor) __GW_D
    int atomicCAS(int *p, int c, int v) {
  return __iAtomicCAS(p, c, v);
}
__GW_D unsigned atomicCAS(unsigned *p, unsigned c, unsigned v) { return __uAtomicCAS(p, c, v); }
__GW_D unsigned long long atomicCAS(unsigned long long *p, unsigned long long c, unsigned long long v) { return __ullAtomicCAS(p, c, v); }
#undef __GW_A2
#undef __GW_D
#endif
