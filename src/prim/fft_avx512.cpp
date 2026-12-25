// fft_avx512.cpp - see fft_kernels.h. Compiled for Isa::Avx512Base.
#include "prim/fft_kernels.h"

#define GW_FFT32 kAvx512Fft32
#define GW_FFT64 kAvx512Fft64
#include "prim/fft_kernels.inl"
