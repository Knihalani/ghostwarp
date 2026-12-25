// kernels_avx512.cpp - see kernels.h. Compiled for Isa::Avx512Base.
#include <immintrin.h>

#include "prim/kernels.h"

#define GW_PRIM_AVX512
#define GW_PRIM_KERNELS kAvx512Kernels
#include "prim/kernels.inl"
