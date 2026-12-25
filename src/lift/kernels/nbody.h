// nbody.h - direct summation of softened inverse-square forces. Private to lift.
//
//   out_i = sum_j m_j (p_j - p_i) / (|p_j - p_i|^2 + eps2)^(3/2)
//
// Reciprocal square roots come from the approximation instruction and one Newton step: relative error about 2^-23, against two correctly rounded operations of the
// kernels. Only plain data and C headers: included by files that are compiled for a higher instruction set, see base/cpu.h.
#pragma once
#include <stdint.h>

namespace gw::lift {

struct Bodies {
  const float* sources;                    // x y z m, consecutive
  int64_t source_step, count;              // floats from one body to the next
  const float* targets;                    // x y z
  int64_t target_step;
  float eps2;
};
// Targets [first, last). out: three floats per target, for target `first` at out[0].
void nbody_baseline(const Bodies& b, int64_t first, int64_t last, float* out);
void nbody_avx512(const Bodies& b, int64_t first, int64_t last, float* out);

}  // namespace gw::lift
