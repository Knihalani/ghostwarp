#include "dense/operand.h"

#include <immintrin.h>

#include <algorithm>
#include <bit>

#include "dense/chain.h"

namespace gw::dense {
namespace {

float widen_one(Dtype from, const void* p) {
  const uint16_t bits = *static_cast<const uint16_t*>(p);
  return from == Dtype::F16 ? _cvtsh_ss(bits) : std::bit_cast<float>(uint32_t(bits) << 16);
}

// Nearest even. A NaN keeps the upper bits of its payload and becomes quiet.
uint16_t to_bf16(float x) {
  const uint32_t u = std::bit_cast<uint32_t>(x);
  if ((u & 0x7fffffff) > 0x7f800000) return uint16_t(u >> 16 | 0x40);
  return uint16_t((u + 0x7fff + (u >> 16 & 1)) >> 16);
}

// One term of a 16-bit operand, by way of fp32 tiles.
void copy_narrow(const Mat& m, Dtype type, PanelCopy c) {
  constexpr int64_t kSteps = 64;
  alignas(64) float tile[64 * kSteps];
  const auto* src = static_cast<const char*>(c.src);
  auto* dst = static_cast<float*>(c.dst);
  for (int64_t k0 = 0; k0 < c.steps; k0 += kSteps) {
    PanelCopy part = c;
    part.steps = std::min(kSteps, c.steps - k0);
    part.src = tile;
    part.dst = dst + k0 * c.width;
    const char* from = src + 2 * k0 * m.cs;
    if (m.rs == 1) {
      for (int64_t k = 0; k < part.steps; k++) widen(type, from + 2 * k * m.cs, c.lanes, tile + 64 * k);
      part.lane = 1;
      part.step = 64;
    } else {
      for (int64_t l = 0; l < c.lanes; l++) {
        const char* row = from + 2 * l * m.rs;
        if (m.cs == 1) widen(type, row, part.steps, tile + 64 * l);
        else for (int64_t k = 0; k < part.steps; k++) tile[64 * l + k] = widen_one(type, row + 2 * k * m.cs);
      }
      part.lane = 64;
      part.step = 1;
    }
    chain_kernels().copy_f32(part);
  }
}

}  // namespace

void widen(Dtype from, const void* src, int64_t n, float* dst) {
  const auto* s = static_cast<const uint16_t*>(src);
  int64_t i = 0;
  if (from == Dtype::F16) {
    for (; i + 8 <= n; i += 8) _mm256_storeu_ps(dst + i, _mm256_cvtph_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(s + i))));
    for (; i < n; i++) dst[i] = _cvtsh_ss(s[i]);
  } else {
    for (; i < n; i++) dst[i] = std::bit_cast<float>(uint32_t(s[i]) << 16);
  }
}

void narrow(const float* src, int64_t n, Dtype to, void* dst) {
  auto* d = static_cast<uint16_t*>(dst);
  int64_t i = 0;
  if (to == Dtype::F16) {
    for (; i + 8 <= n; i += 8) _mm_storeu_si128(reinterpret_cast<__m128i*>(d + i), _mm256_cvtps_ph(_mm256_loadu_ps(src + i), _MM_FROUND_TO_NEAREST_INT));
    for (; i < n; i++) d[i] = _cvtss_sh(src[i], _MM_FROUND_TO_NEAREST_INT);
  } else {
    for (; i < n; i++) d[i] = to_bf16(src[i]);
  }
}

template <class T> void read_panel(const Operand& x, int64_t lane0, int64_t lanes, int64_t step0, int64_t steps, int32_t width, T* dst) {
  const ChainKernels& kernels = chain_kernels();
  for (uint32_t t = 0; t < x.sum.n; t++) {
    const Mat& m = x.sum.t[t].m;
    const PanelCopy c{element(m, x.type, lane0, step0), m.rs, m.cs, lanes, steps, width, dst, x.sum.t[t].coef, t > 0};
    if (x.type == Dtype::F64) kernels.copy_f64(c);
    else if (x.type == Dtype::F32) kernels.copy_f32(c);
    else copy_narrow(m, x.type, c);
  }
}
template void read_panel(const Operand&, int64_t, int64_t, int64_t, int64_t, int32_t, float*);
template void read_panel(const Operand&, int64_t, int64_t, int64_t, int64_t, int32_t, double*);

}  // namespace gw::dense
