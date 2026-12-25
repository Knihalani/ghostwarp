// convolve.h - weighted sums over a window, in the order of the source loop. Private to lift.
// Only plain data and C headers: included by files that are compiled for a higher instruction set, see base/cpu.h.
#pragma once
#include <stdint.h>

namespace gw::lift {

enum class Accumulate : uint8_t { Fused, Rounded, Integer };  // s = fma(w, a, s); s = s + w * a; the same modulo 2^32
struct Tap {
  const void* line;                        // of 32-bit elements
  uint32_t weight;                         // bits
};
// out[x] = start, then for every tap in order: out[x] <- weight * line[x]. x < n. All arrays are 32-bit elements.
void convolve_baseline(Accumulate mode, const Tap* taps, int64_t count, uint32_t start, void* out, int64_t n);
void convolve_avx512(Accumulate mode, const Tap* taps, int64_t count, uint32_t start, void* out, int64_t n);

}  // namespace gw::lift
