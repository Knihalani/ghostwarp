/* cufft.h - the cuFFT interface on top of ghostwarp's FFT. Written from the public API documentation. C and C++.
 *
 * Plans of rank 1 to 3, all six transform types, basic and advanced data layout, 32- and 64-bit sizes. Transforms are submitted to the plan's stream and are
 * ordered with launches and copies like any other operation. Not provided: callbacks, multi-GPU plans, half precision. */
#ifndef GHOSTWARP_CUFFT_H
#define GHOSTWARP_CUFFT_H
#include <stddef.h>

#if defined(__has_include)
#if __has_include(<cuda_runtime_api.h>)
#include <cuda_runtime_api.h>
#define GW_CUFFT_HAS_CUDA 1
#endif
#endif
#ifndef GW_CUFFT_HAS_CUDA
typedef struct CUstream_st* cudaStream_t;
typedef struct float2 { float x, y; } float2;
typedef struct double2 { double x, y; } double2;
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum cufftResult_t {
  CUFFT_SUCCESS = 0x0, CUFFT_INVALID_PLAN = 0x1, CUFFT_ALLOC_FAILED = 0x2, CUFFT_INVALID_TYPE = 0x3, CUFFT_INVALID_VALUE = 0x4, CUFFT_INTERNAL_ERROR = 0x5,
  CUFFT_EXEC_FAILED = 0x6, CUFFT_SETUP_FAILED = 0x7, CUFFT_INVALID_SIZE = 0x8, CUFFT_UNALIGNED_DATA = 0x9, CUFFT_INCOMPLETE_PARAMETER_LIST = 0xA,
  CUFFT_INVALID_DEVICE = 0xB, CUFFT_PARSE_ERROR = 0xC, CUFFT_NO_WORKSPACE = 0xD, CUFFT_NOT_IMPLEMENTED = 0xE, CUFFT_LICENSE_ERROR = 0x0F, CUFFT_NOT_SUPPORTED = 0x10
} cufftResult;

typedef float cufftReal;
typedef double cufftDoubleReal;
typedef float2 cufftComplex;
typedef double2 cufftDoubleComplex;

#define CUFFT_FORWARD -1
#define CUFFT_INVERSE 1

typedef enum cufftType_t { CUFFT_R2C = 0x2a, CUFFT_C2R = 0x2c, CUFFT_C2C = 0x29, CUFFT_D2Z = 0x6a, CUFFT_Z2D = 0x6c, CUFFT_Z2Z = 0x69 } cufftType;
typedef enum cufftProperty_t { CUFFT_VERSION_MAJOR = 0x0, CUFFT_VERSION_MINOR = 0x1, CUFFT_VERSION_PATCH = 0x2 } cufftProperty;
#define CUFFT_COMPATIBILITY_DEFAULT CUFFT_COMPATIBILITY_FFTW_PADDING
typedef enum cufftCompatibility_t { CUFFT_COMPATIBILITY_FFTW_PADDING = 0x01 } cufftCompatibility;

typedef int cufftHandle;
#define CUFFT_PLAN_NULL ((cufftHandle)-1)

#ifndef CUFFTAPI
#define CUFFTAPI __attribute__((visibility("default")))
#endif

CUFFTAPI cufftResult cufftPlan1d(cufftHandle* plan, int nx, cufftType type, int batch);
CUFFTAPI cufftResult cufftPlan2d(cufftHandle* plan, int nx, int ny, cufftType type);
CUFFTAPI cufftResult cufftPlan3d(cufftHandle* plan, int nx, int ny, int nz, cufftType type);
CUFFTAPI cufftResult cufftPlanMany(cufftHandle* plan, int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch);

CUFFTAPI cufftResult cufftCreate(cufftHandle* handle);
CUFFTAPI cufftResult cufftMakePlan1d(cufftHandle plan, int nx, cufftType type, int batch, size_t* work_size);
CUFFTAPI cufftResult cufftMakePlan2d(cufftHandle plan, int nx, int ny, cufftType type, size_t* work_size);
CUFFTAPI cufftResult cufftMakePlan3d(cufftHandle plan, int nx, int ny, int nz, cufftType type, size_t* work_size);
CUFFTAPI cufftResult cufftMakePlanMany(cufftHandle plan, int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch,
                                       size_t* work_size);
CUFFTAPI cufftResult cufftMakePlanMany64(cufftHandle plan, int rank, long long* n, long long* inembed, long long istride, long long idist, long long* onembed, long long ostride,
                                         long long odist, cufftType type, long long batch, size_t* work_size);

CUFFTAPI cufftResult cufftEstimate1d(int nx, cufftType type, int batch, size_t* work_size);
CUFFTAPI cufftResult cufftEstimate2d(int nx, int ny, cufftType type, size_t* work_size);
CUFFTAPI cufftResult cufftEstimate3d(int nx, int ny, int nz, cufftType type, size_t* work_size);
CUFFTAPI cufftResult cufftEstimateMany(int rank, int* n, int* inembed, int istride, int idist, int* onembed, int ostride, int odist, cufftType type, int batch, size_t* work_size);
CUFFTAPI cufftResult cufftGetSize(cufftHandle handle, size_t* work_size);
CUFFTAPI cufftResult cufftSetWorkArea(cufftHandle plan, void* work_area);
CUFFTAPI cufftResult cufftSetAutoAllocation(cufftHandle plan, int auto_allocate);

CUFFTAPI cufftResult cufftExecC2C(cufftHandle plan, cufftComplex* idata, cufftComplex* odata, int direction);
CUFFTAPI cufftResult cufftExecR2C(cufftHandle plan, cufftReal* idata, cufftComplex* odata);
CUFFTAPI cufftResult cufftExecC2R(cufftHandle plan, cufftComplex* idata, cufftReal* odata);
CUFFTAPI cufftResult cufftExecZ2Z(cufftHandle plan, cufftDoubleComplex* idata, cufftDoubleComplex* odata, int direction);
CUFFTAPI cufftResult cufftExecD2Z(cufftHandle plan, cufftDoubleReal* idata, cufftDoubleComplex* odata);
CUFFTAPI cufftResult cufftExecZ2D(cufftHandle plan, cufftDoubleComplex* idata, cufftDoubleReal* odata);

CUFFTAPI cufftResult cufftSetStream(cufftHandle plan, cudaStream_t stream);
CUFFTAPI cufftResult cufftDestroy(cufftHandle plan);
CUFFTAPI cufftResult cufftGetVersion(int* version);
CUFFTAPI cufftResult cufftGetProperty(cufftProperty type, int* value);

#ifdef __cplusplus
}
#endif
#endif
