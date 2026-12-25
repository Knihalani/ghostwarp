#ifndef __VECTOR_FUNCTIONS_H__
#define __VECTOR_FUNCTIONS_H__
#include "vector_types.h"
#if defined(__cplusplus) && __cplusplus >= 201402L
#define __GW_VF static inline __host__ __device__ constexpr
#else
#define __GW_VF static inline __host__ __device__
#endif
#if defined(__cplusplus)
#define __GW_VF_INIT = {} /* a constexpr function must not leave it uninitialised */
#else
#define __GW_VF_INIT
#endif
__GW_VF char1 make_char1(signed char x) {
  char1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF char2 make_char2(signed char x, signed char y) {
  char2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF char3 make_char3(signed char x, signed char y, signed char z) {
  char3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF char4 make_char4(signed char x, signed char y, signed char z, signed char w) {
  char4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF uchar1 make_uchar1(unsigned char x) {
  uchar1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF uchar2 make_uchar2(unsigned char x, unsigned char y) {
  uchar2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF uchar3 make_uchar3(unsigned char x, unsigned char y, unsigned char z) {
  uchar3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF uchar4 make_uchar4(unsigned char x, unsigned char y, unsigned char z, unsigned char w) {
  uchar4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF short1 make_short1(short x) {
  short1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF short2 make_short2(short x, short y) {
  short2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF short3 make_short3(short x, short y, short z) {
  short3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF short4 make_short4(short x, short y, short z, short w) {
  short4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF ushort1 make_ushort1(unsigned short x) {
  ushort1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF ushort2 make_ushort2(unsigned short x, unsigned short y) {
  ushort2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF ushort3 make_ushort3(unsigned short x, unsigned short y, unsigned short z) {
  ushort3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF ushort4 make_ushort4(unsigned short x, unsigned short y, unsigned short z, unsigned short w) {
  ushort4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF int1 make_int1(int x) {
  int1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF int2 make_int2(int x, int y) {
  int2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF int3 make_int3(int x, int y, int z) {
  int3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF int4 make_int4(int x, int y, int z, int w) {
  int4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF uint1 make_uint1(unsigned int x) {
  uint1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF uint2 make_uint2(unsigned int x, unsigned int y) {
  uint2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF uint3 make_uint3(unsigned int x, unsigned int y, unsigned int z) {
  uint3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF uint4 make_uint4(unsigned int x, unsigned int y, unsigned int z, unsigned int w) {
  uint4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF long1 make_long1(long int x) {
  long1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF long2 make_long2(long int x, long int y) {
  long2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF long3 make_long3(long int x, long int y, long int z) {
  long3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF long4 make_long4(long int x, long int y, long int z, long int w) {
  long4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF ulong1 make_ulong1(unsigned long int x) {
  ulong1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF ulong2 make_ulong2(unsigned long int x, unsigned long int y) {
  ulong2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF ulong3 make_ulong3(unsigned long int x, unsigned long int y, unsigned long int z) {
  ulong3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF ulong4 make_ulong4(unsigned long int x, unsigned long int y, unsigned long int z, unsigned long int w) {
  ulong4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF longlong1 make_longlong1(long long int x) {
  longlong1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF longlong2 make_longlong2(long long int x, long long int y) {
  longlong2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF longlong3 make_longlong3(long long int x, long long int y, long long int z) {
  longlong3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF longlong4 make_longlong4(long long int x, long long int y, long long int z, long long int w) {
  longlong4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF ulonglong1 make_ulonglong1(unsigned long long int x) {
  ulonglong1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF ulonglong2 make_ulonglong2(unsigned long long int x, unsigned long long int y) {
  ulonglong2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF ulonglong3 make_ulonglong3(unsigned long long int x, unsigned long long int y, unsigned long long int z) {
  ulonglong3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF ulonglong4 make_ulonglong4(unsigned long long int x, unsigned long long int y, unsigned long long int z, unsigned long long int w) {
  ulonglong4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF float1 make_float1(float x) {
  float1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF float2 make_float2(float x, float y) {
  float2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF float3 make_float3(float x, float y, float z) {
  float3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF float4 make_float4(float x, float y, float z, float w) {
  float4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
__GW_VF double1 make_double1(double x) {
  double1 t __GW_VF_INIT;
  t.x = x;
  return t;
}
__GW_VF double2 make_double2(double x, double y) {
  double2 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  return t;
}
__GW_VF double3 make_double3(double x, double y, double z) {
  double3 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  return t;
}
__GW_VF double4 make_double4(double x, double y, double z, double w) {
  double4 t __GW_VF_INIT;
  t.x = x;
  t.y = y;
  t.z = z;
  t.w = w;
  return t;
}
#undef __GW_VF
#undef __GW_VF_INIT
#endif
