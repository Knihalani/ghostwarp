/* gwfft.h - ghostwarp's FFT as part of the C API of libghostwarp.so, for libcufft and for bindings. The functions are synchronous and run where they are called:
 * wrap gwFftExec in gwLaunchNative to run it in stream order. Conventions are those of cuFFT: unnormalised, interleaved complex numbers. */
#ifndef GHOSTWARP_GWFFT_H
#define GHOSTWARP_GWFFT_H
#include "ghostwarp/ghostwarp.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct gwFftPlan gwFftPlan;                      /* immutable, may be used by several threads at once */
enum { GW_FFT_C2C = 0, GW_FFT_R2C = 1, GW_FFT_C2R = 2, GW_FFT_Z2Z = 3, GW_FFT_D2Z = 4, GW_FFT_Z2D = 5 };

/* The arguments of cufftPlanMany. inembed and onembed null: contiguous arrays, strides and distances are ignored. */
GW_API gwResult gwFftPlanMany(gwFftPlan** out, uint32_t rank, const int64_t* n, const int64_t* inembed, int64_t istride, int64_t idist, const int64_t* onembed,
                              int64_t ostride, int64_t odist, uint32_t type, int64_t batch);
GW_API void gwFftDestroy(gwFftPlan* p);
GW_API size_t gwFftScratchBytes(const gwFftPlan* p);
/* Bytes that a transform may touch, for gwSpan. */
GW_API void gwFftSpans(const gwFftPlan* p, int in_place, size_t* in_bytes, size_t* out_bytes);
/* scratch: null, or gwFftScratchBytes(p) bytes. inverse is ignored for real transforms. */
GW_API gwResult gwFftExec(const gwFftPlan* p, const void* in, void* out, int inverse, void* scratch, size_t scratch_bytes);

#ifdef __cplusplus
}
#endif
#endif
