// int_generic.cpp - integer kernels in plain C++, which the compiler vectorises for the build baseline.
//
// 8-bit numbers are widened to 16 bits: panels are [pair of steps][lane][2], and a pair of steps contributes a0 * b0 + a1 * b1, which PMADDWD computes exactly for
// every combination of signs. 32-bit numbers stay as they are: [step][lane].
#include <cstring>

#include "dense/int_kernels.h"

namespace gw::dense {
namespace {

template <class T> void pack8(const IntPanel& p) {
  auto* const dst = static_cast<int16_t*>(p.dst);
  const int64_t rounded = (p.steps + kIntGroup - 1) / kIntGroup * kIntGroup;
  memset(dst, 0, size_t(rounded) * 32 * 2);
  for (int64_t k = 0; k < p.steps; k++) {
    const T* const src = static_cast<const T*>(p.src) + k * p.step;
    int16_t* const to = dst + k / 2 * 64 + k % 2;
    for (int64_t l = 0; l < p.lanes; l++) to[2 * l] = src[l * p.lane];
  }
}

void block8(const IntBlock& c) {
  const auto *a = static_cast<const int16_t*>(c.a), *b = static_cast<const int16_t*>(c.b);
  memset(c.out, 0, 32 * 32 * 4);
  for (int64_t pair = 0; pair < c.groups * kIntGroup / 2; pair++, a += 64, b += 64) {
    for (int i = 0; i < 32; i++) {
      const int32_t a0 = a[2 * i], a1 = a[2 * i + 1];
      int32_t* const out = c.out + i * 32;
      for (int j = 0; j < 32; j++) out[j] = int32_t(uint32_t(out[j]) + uint32_t(a0 * b[2 * j] + a1 * b[2 * j + 1]));
    }
  }
}

void pack32(const IntPanel& p) {
  auto* const dst = static_cast<uint32_t*>(p.dst);
  const int64_t rounded = (p.steps + kIntGroup - 1) / kIntGroup * kIntGroup;
  memset(dst, 0, size_t(rounded) * 32 * 4);
  for (int64_t k = 0; k < p.steps; k++) {
    const uint32_t* const src = static_cast<const uint32_t*>(p.src) + k * p.step;
    for (int64_t l = 0; l < p.lanes; l++) dst[k * 32 + l] = src[l * p.lane];
  }
}

void block32(const IntBlock& c) {
  const auto *a = static_cast<const uint32_t*>(c.a), *b = static_cast<const uint32_t*>(c.b);
  auto* const out = reinterpret_cast<uint32_t*>(c.out);
  memset(out, 0, 32 * 32 * 4);
  for (int64_t k = 0; k < c.groups * kIntGroup; k++, a += 32, b += 32) {
    for (int i = 0; i < 32; i++) {
      const uint32_t x = a[i];
      for (int j = 0; j < 32; j++) out[i * 32 + j] += x * b[j];
    }
  }
}

void sum_block(const IntSum& s) {
  for (int32_t i = 0; i < s.m; i++) {
    int32_t* const c = s.c + i * s.c_row;
    const int32_t* const block = s.block + i * 32;
    if (s.add) for (int32_t j = 0; j < s.n; j++) c[j] = int32_t(uint32_t(c[j]) + uint32_t(block[j]));
    else memcpy(c, block, size_t(s.n) * 4);
  }
}

}  // namespace

constinit const IntKernels kIntGeneric = {
    kIntGroup * 32 * 2, {pack8<uint8_t>, pack8<int8_t>}, {pack8<uint8_t>, pack8<int8_t>}, {block8, block8, block8}, pack32, pack32, block32, sum_block};
}  // namespace gw::dense
