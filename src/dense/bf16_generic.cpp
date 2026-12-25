// bf16_generic.cpp - the bf16 kernels in plain C++. They also say what the others compute, and are what the tests compare those with.
#include <xmmintrin.h>

#include <bit>
#include <cmath>
#include <cstring>

#include "dense/bf16.h"

namespace gw::dense {
namespace {

uint16_t round_to_bf16(float x) {
  const uint32_t u = std::bit_cast<uint32_t>(x), magnitude = u & 0x7fffffff;
  if (magnitude < 0x00800000) return uint16_t(u >> 16 & 0x8000);
  if (magnitude > 0x7f800000) return uint16_t(u >> 16 | 0x40);
  return uint16_t((u + 0x7fff + (u >> 16 & 1)) >> 16);
}
float widen(uint16_t x) { return std::bit_cast<float>(uint32_t(x) << 16); }

void split(float x, int parts, uint16_t* part) {
  const uint32_t magnitude = std::bit_cast<uint32_t>(x) & 0x7fffffff;
  for (int p = 0; p < parts; p++) {
    part[p] = round_to_bf16(x);
    if (parts == 1) break;
    if (p == 0 && magnitude >= 0x7f800000) x = 0;                     // nothing remains of infinities and NaNs
    else {
      if ((part[p] & 0x7fff) == 0x7f80) part[p]--;                    // a finite number must not become infinite
      x -= widen(part[p]);
    }
  }
}

// Position of the number for (lane, step) in tiles of A and of B.
int64_t place_in_a(int64_t lane, int64_t step) { return lane * 32 + step; }
int64_t place_in_b(int64_t lane, int64_t step) { return lane / 16 * 512 + step / 2 * 32 + lane % 16 * 2 + step % 2; }

template <bool kIsA> void split_panel(const SplitPanel& s) {
  auto* const dst = static_cast<uint16_t*>(s.dst);
  memset(dst, 0, size_t(panel_bytes(s.steps, s.parts)));
  for (int64_t k = 0; k < s.steps; k++) {
    for (int64_t lane = 0; lane < s.lanes; lane++) {
      const float x = kIsA ? s.src[lane * s.line + k] : s.src[k * s.line + lane];
      uint16_t part[3];
      split(x, s.parts, part);
      for (int p = 0; p < s.parts; p++) dst[(k / kGroup * s.parts + p) * (kTiles / 2) + (kIsA ? place_in_a(lane, k % kGroup) : place_in_b(lane, k % kGroup))] = part[p];
      const uint32_t magnitude = std::bit_cast<uint32_t>(x) & 0x7fffffff;
      if (s.lane_largest && magnitude > s.lane_largest[lane]) s.lane_largest[lane] = magnitude;
    }
  }
}

template <int kParts> void block(const Bf16Block& c) {
  const unsigned saved = _mm_getcsr();
  _mm_setcsr(0x9fc0);                                          // denormals are zero, results are flushed, no exceptions, as in the tile unit
  memset(c.out, 0, 32 * 32 * sizeof(float));
  for (int64_t g = 0; g < c.groups; g++) {
    for (int n = 0; n < (kParts == 1 ? 1 : 3); n++) {
      const PartProduct p = kParts == 1 ? PartProduct{0, 0} : kTwoParts[n];
      const uint16_t* const a = static_cast<const uint16_t*>(c.a) + (g * kParts + p.a) * (kTiles / 2);
      const uint16_t* const b = static_cast<const uint16_t*>(c.b) + (g * kParts + p.b) * (kTiles / 2);
      for (int64_t i = 0; i < 32; i++) {
        for (int64_t j = 0; j < 32; j++) {
          float even = 0, odd = 0;
          for (int64_t k = 0; k < kGroup; k += 2) {
            even = __builtin_fmaf(widen(a[place_in_a(i, k)]), widen(b[place_in_b(j, k)]), even);
            odd = __builtin_fmaf(widen(a[place_in_a(i, k + 1)]), widen(b[place_in_b(j, k + 1)]), odd);
          }
          c.out[i * 32 + j] += even + odd;
        }
      }
    }
  }
  _mm_setcsr(saved);
}

}  // namespace

constinit const Bf16Kernels kBf16Generic = {split_panel<true>, split_panel<false>, {block<1>, block<2>, nullptr}};
}  // namespace gw::dense
