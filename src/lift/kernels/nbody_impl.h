// The loop of nbody.h; included by one file per instruction set, which defines V, kLanes and approximate_rsqrt() in namespace gw::lift::(anonymous).
namespace gw::lift {
namespace {

inline V broadcast(float x) { return V{} + x; }
inline V reciprocal_root(V r2) {
  const V largest = broadcast(3.402823466e38f);
  r2 = r2 > largest ? largest : r2;        // the root of infinity is 0, but the Newton step would make it NaN. A NaN stays one
  const V r = approximate_rsqrt(r2);
  return r * (broadcast(1.5f) - broadcast(0.5f) * r2 * r * r);
}
void run(const Bodies& b, int64_t first, int64_t last, float* out) {
  constexpr int kGroups = 2;               // vectors of targets that advance together
  constexpr int kTargets = kGroups * kLanes;
  for (int64_t i = first; i < last; i += kTargets) {
    const int n = int(last - i < kTargets ? last - i : kTargets);
    alignas(64) float position[3][kTargets] = {}, sum[3][kTargets];
    for (int t = 0; t < n; t++)
      for (int d = 0; d < 3; d++) position[d][t] = b.targets[(i + t) * b.target_step + d];
    V p[kGroups][3], a[kGroups][3];
    for (int g = 0; g < kGroups; g++)
      for (int d = 0; d < 3; d++) {
        memcpy(&p[g][d], position[d] + g * kLanes, sizeof(V));
        a[g][d] = V{};
      }
    const float* s = b.sources;
    const V eps2 = broadcast(b.eps2);
    for (int64_t j = 0; j < b.count; j++, s += b.source_step) {
      const V x = broadcast(s[0]), y = broadcast(s[1]), z = broadcast(s[2]), m = broadcast(s[3]);
#pragma clang loop unroll(full)
      for (int g = 0; g < kGroups; g++) {
        const V dx = x - p[g][0], dy = y - p[g][1], dz = z - p[g][2];
        const V r2 = __builtin_elementwise_fma(dx, dx, __builtin_elementwise_fma(dy, dy, __builtin_elementwise_fma(dz, dz, eps2)));
        const V r = reciprocal_root(r2), w = m * r * (r * r);
        a[g][0] = __builtin_elementwise_fma(dx, w, a[g][0]);
        a[g][1] = __builtin_elementwise_fma(dy, w, a[g][1]);
        a[g][2] = __builtin_elementwise_fma(dz, w, a[g][2]);
      }
    }
    for (int g = 0; g < kGroups; g++)
      for (int d = 0; d < 3; d++) memcpy(sum[d] + g * kLanes, &a[g][d], sizeof(V));
    for (int t = 0; t < n; t++)
      for (int d = 0; d < 3; d++) out[(i - first + t) * 3 + d] = sum[d][t];
  }
}

}  // namespace
}  // namespace gw::lift
