// Stub: scalar libm versions. Correct and slow, so that callers can be tested. Prototype: scratchpad dense/nnops.h.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "ghostwarp/dense.h"

namespace gw::dense {
void quantize_u8(const float* x, int64_t n, uint8_t* out, QuantRow* q) {
  float lo = 0, hi = 0;
  for (int64_t i = 0; i < n; i++) { lo = std::min(lo, x[i]); hi = std::max(hi, x[i]); }
  q->scale = hi > lo ? (hi - lo) / 255.0f : 1.0f;
  q->zero = int32_t(std::nearbyint(-lo / q->scale));
  for (int64_t i = 0; i < n; i++) out[i] = uint8_t(std::clamp(int32_t(std::nearbyint(x[i] / q->scale)) + q->zero, 0, 255));
}
void exp_f32(const float* x, float* y, int64_t n) { for (int64_t i = 0; i < n; i++) y[i] = float(std::exp(double(x[i]))); }
void tanh_f32(const float* x, float* y, int64_t n) { for (int64_t i = 0; i < n; i++) y[i] = float(std::tanh(double(x[i]))); }
void silu_f32(const float* x, float* y, int64_t n) { for (int64_t i = 0; i < n; i++) y[i] = float(x[i] / (1 + std::exp(-double(x[i])))); }
void gelu_erf_f32(const float* x, float* y, int64_t n) { for (int64_t i = 0; i < n; i++) y[i] = float(0.5 * x[i] * std::erfc(-x[i] * 0.70710678118654752)); }
void gelu_tanh_f32(const float* x, float* y, int64_t n) { for (int64_t i = 0; i < n; i++) { double v = x[i]; y[i] = float(0.5 * v * (1 + std::tanh(0.79788456080286536 * (v + 0.044715 * v * v * v)))); } }
void softmax_f32(const float* x, float* y, int64_t n) {
  if (n <= 0) return;
  const double m = *std::max_element(x, x + n);
  double s = 0;
  for (int64_t i = 0; i < n; i++) s += std::exp(x[i] - m);
  for (int64_t i = 0; i < n; i++) y[i] = float(std::exp(x[i] - m) / s);
}
void rmsnorm_f32(const float* x, const float* g, float* y, int64_t n, float eps) {
  double s = 0;
  for (int64_t i = 0; i < n; i++) s += double(x[i]) * x[i];
  const double r = 1 / std::sqrt(s / double(n) + eps);
  for (int64_t i = 0; i < n; i++) y[i] = float(x[i] * r * g[i]);
}
void layernorm_f32(const float* x, const float* g, const float* b, float* y, int64_t n, float eps) {
  double m = 0, v = 0;
  for (int64_t i = 0; i < n; i++) m += x[i];
  m /= double(n);
  for (int64_t i = 0; i < n; i++) v += (x[i] - m) * (x[i] - m);
  const double r = 1 / std::sqrt(v / double(n) + eps);
  for (int64_t i = 0; i < n; i++) y[i] = float((x[i] - m) * r * g[i] + b[i]);
}
}  // namespace gw::dense
