// nbody.h with vectors of 512 bits.
#include <immintrin.h>
#include <string.h>

#include "lift/kernels/nbody.h"

namespace gw::lift {
namespace {
typedef float V __attribute__((vector_size(64)));
constexpr int kLanes = 16;
inline V approximate_rsqrt(V x) { return _mm512_rsqrt14_ps(x); }
}  // namespace
}  // namespace gw::lift
#include "lift/kernels/nbody_impl.h"

namespace gw::lift {
void nbody_avx512(const Bodies& b, int64_t first, int64_t last, float* out) { run(b, first, last, out); }
}  // namespace gw::lift
