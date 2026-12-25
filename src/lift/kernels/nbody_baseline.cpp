// nbody.h with vectors of 256 bits.
#include <immintrin.h>
#include <string.h>

#include "lift/kernels/nbody.h"

namespace gw::lift {
namespace {
typedef float V __attribute__((vector_size(32)));
constexpr int kLanes = 8;
inline V approximate_rsqrt(V x) { return _mm256_rsqrt_ps(x); }  // 12 bits: one Newton step gives 23
}  // namespace
}  // namespace gw::lift
#include "lift/kernels/nbody_impl.h"

namespace gw::lift {
void nbody_baseline(const Bodies& b, int64_t first, int64_t last, float* out) { run(b, first, last, out); }
}  // namespace gw::lift
