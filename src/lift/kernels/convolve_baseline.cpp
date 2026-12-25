// convolve.h with vectors of 256 bits.
static constexpr int kVectorBytes = 32;
#include "lift/kernels/convolve_impl.h"

namespace gw::lift {
void convolve_baseline(Accumulate mode, const Tap* taps, int64_t count, uint32_t start, void* out, int64_t n) { convolve(mode, taps, count, start, out, n); }
}  // namespace gw::lift
