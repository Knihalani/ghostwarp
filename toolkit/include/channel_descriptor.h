#ifndef __CHANNEL_DESCRIPTOR_H__
#define __CHANNEL_DESCRIPTOR_H__
#include "driver_types.h"
#include "cuda_runtime_api.h"
#if defined(__cplusplus)
static inline __host__ struct cudaChannelFormatDesc cudaCreateChannelDesc(int x, int y, int z, int w, enum cudaChannelFormatKind f) {
  cudaChannelFormatDesc d = {x, y, z, w, f};
  return d;
}
template <class T>
__inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc(void) {
  return cudaCreateChannelDesc(0, 0, 0, 0, cudaChannelFormatKindNone);
}
#define __GW_CD(T, N, K)                                                        \
  template <>                                                                   \
  __inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<T##1>(void) { \
    return cudaCreateChannelDesc(N, 0, 0, 0, K);                                \
  }                                                                             \
  template <>                                                                   \
  __inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<T##2>(void) { \
    return cudaCreateChannelDesc(N, N, 0, 0, K);                                \
  }                                                                             \
  template <>                                                                   \
  __inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<T##4>(void) { \
    return cudaCreateChannelDesc(N, N, N, N, K);                                \
  }
__GW_CD(char, 8, cudaChannelFormatKindSigned)
__GW_CD(uchar, 8, cudaChannelFormatKindUnsigned) __GW_CD(short, 16, cudaChannelFormatKindSigned) __GW_CD(ushort, 16, cudaChannelFormatKindUnsigned)
    __GW_CD(int, 32, cudaChannelFormatKindSigned) __GW_CD(uint, 32, cudaChannelFormatKindUnsigned) __GW_CD(float, 32, cudaChannelFormatKindFloat)
#undef __GW_CD
        template <>
        __inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<float>(void) {
  return cudaCreateChannelDesc(32, 0, 0, 0, cudaChannelFormatKindFloat);
}
template <>
__inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<int>(void) {
  return cudaCreateChannelDesc(32, 0, 0, 0, cudaChannelFormatKindSigned);
}
template <>
__inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<unsigned>(void) {
  return cudaCreateChannelDesc(32, 0, 0, 0, cudaChannelFormatKindUnsigned);
}
template <>
__inline__ __host__ cudaChannelFormatDesc cudaCreateChannelDesc<unsigned char>(void) {
  return cudaCreateChannelDesc(8, 0, 0, 0, cudaChannelFormatKindUnsigned);
}
#endif
#endif
