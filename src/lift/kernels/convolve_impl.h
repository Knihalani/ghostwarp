// The loops of convolve.h for vectors of kVectorBytes; included by one file per instruction set. Everything has internal linkage.
#include <string.h>

#include "lift/kernels/convolve.h"

namespace gw::lift {
namespace {

typedef float VF __attribute__((vector_size(kVectorBytes)));
typedef uint32_t VI __attribute__((vector_size(kVectorBytes)));
constexpr int kLanes = kVectorBytes / 4;

template <Accumulate mode, class V, class T>
inline __attribute__((always_inline)) void accumulate(const Tap* taps, int64_t count, T start, char* out, int64_t n) {
  constexpr int kVectors = 8;              // accumulators that advance together: enough to hide the latency of the multiply-add
  int64_t x = 0;
  const auto columns = [&]<int vectors>() {
    V sum[vectors];
    for (int v = 0; v < vectors; v++) sum[v] = V{} + start;
    for (int64_t t = 0; t < count; t++) {
      T w;
      memcpy(&w, &taps[t].weight, 4);
      const V weight = V{} + w;
      const char* line = static_cast<const char*>(taps[t].line) + x * 4;
#pragma clang loop unroll(full)
      for (int v = 0; v < vectors; v++) {
        V a;
        memcpy(&a, line + v * kVectorBytes, kVectorBytes);
        if constexpr (mode == Accumulate::Fused) sum[v] = __builtin_elementwise_fma(weight, a, sum[v]);
        else sum[v] = sum[v] + weight * a;
      }
    }
    for (int v = 0; v < vectors; v++) memcpy(out + x * 4 + v * kVectorBytes, &sum[v], kVectorBytes);
    x += vectors * kLanes;
  };
  while (x + kVectors * kLanes <= n) columns.template operator()<kVectors>();
  while (x + kLanes <= n) columns.template operator()<1>();
  for (; x < n; x++) {
    T sum = start;
    for (int64_t t = 0; t < count; t++) {
      T w, a;
      memcpy(&w, &taps[t].weight, 4);
      memcpy(&a, static_cast<const char*>(taps[t].line) + x * 4, 4);
      if constexpr (mode == Accumulate::Fused) sum = __builtin_fmaf(w, a, sum);
      else sum = sum + w * a;
    }
    memcpy(out + x * 4, &sum, 4);
  }
}
void convolve(Accumulate mode, const Tap* taps, int64_t count, uint32_t start, void* out, int64_t n) {
  float f;
  memcpy(&f, &start, 4);
  char* const to = static_cast<char*>(out);
  switch (mode) {
    case Accumulate::Fused: return accumulate<Accumulate::Fused, VF, float>(taps, count, f, to, n);
    case Accumulate::Rounded: return accumulate<Accumulate::Rounded, VF, float>(taps, count, f, to, n);
    case Accumulate::Integer: return accumulate<Accumulate::Integer, VI, uint32_t>(taps, count, start, to, n);
  }
}

}  // namespace
}  // namespace gw::lift
