// The C++ names of the math functions with float arguments, plain and in std: round(x), std::fmax(x, y), hypot(x, y)... Clang declares them for the
// device, but the headers of the toolkit have to define them.
#include "program.h"

constexpr int kFloats = 34, kInts = 8;

__global__ void plain(const float* in, float* out, long long* integers, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const float x = in[i], y = in[(i + 1) % n], p = fabs(x) + 0.5f, u = x / (fabs(x) + 1);
  float whole;
  int e, q;
  float* r = out + kFloats * i;
  r[0] = round(x), r[1] = trunc(x), r[2] = rint(x), r[3] = nearbyint(y), r[4] = floor(x), r[5] = ceil(x), r[6] = fmax(x, y), r[7] = fmin(x, y);
  r[8] = fdim(x, y), r[9] = fma(x, y, p), r[10] = fmod(x, p), r[11] = remainder(x, p), r[12] = remquo(x, p, &q), r[13] = modf(x, &whole) + whole;
  r[14] = frexp(x, &e), r[15] = ldexp(x, 3), r[16] = scalbn(x, -2), r[17] = scalbln(x, 4), r[18] = logb(p), r[19] = copysign(x, y), r[20] = nextafter(x, y);
  r[21] = sqrt(p);
  r[22] = fabs(x) + std::abs(y);
  for (int k = 23; k < kFloats; k++) r[k] = u;
  long long* l = integers + kInts * i;
  l[0] = lround(x), l[1] = lrint(x), l[2] = llround(y), l[3] = llrint(y), l[4] = ilogb(p), l[5] = e, l[6] = q & 7;  // the quotient's low bits are all that is promised
  l[7] = isnan(x) + 2 * isinf(x) + 4 * isfinite(x) + 8 * signbit(x);
}
__global__ void transcendental(const float* in, float* out, int n) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  if (i >= n) return;
  const float x = in[i], y = in[(i + 1) % n], p = std::fabs(x) + 0.5f, u = x / (std::fabs(x) + 1);
  float* r = out + kFloats * i;
  r[0] = std::log2(p), r[1] = std::log1p(p), r[2] = std::exp2(u), r[3] = std::expm1(u), r[4] = std::hypot(x, y), r[5] = std::cbrt(x);
  r[6] = std::erf(u), r[7] = std::erfc(u), r[8] = std::tgamma(p / 2), r[9] = std::lgamma(p), r[10] = std::asinh(x), r[11] = std::acosh(p + 1);
  r[12] = std::atanh(u), r[13] = std::sin(x), r[14] = std::cos(x), r[15] = std::tan(u), r[16] = std::exp(u), r[17] = std::log(p), r[18] = std::log10(p);
  r[19] = std::pow(p, u), r[20] = std::atan2(x, y), r[21] = std::sinh(u), r[22] = std::cosh(u), r[23] = std::tanh(x), r[24] = std::asin(u), r[25] = std::acos(u);
  r[26] = std::atan(x), r[27] = std::sqrt(p), r[28] = std::round(x), r[29] = std::fmax(x, y), r[30] = std::fmin(x, y), r[31] = std::trunc(y);
  r[32] = std::fma(x, y, p), r[33] = std::floor(x) + std::ceil(y);
}

int main() {
  for (int n : {1, 5, 257, 6000}) {
    Random r(n);
    Buffer<float> in(make<float>(n, [&](size_t i) { return i % 11 == 3 ? float(r.below(20) - 10) / 2 : (r.uniform() - 0.5f) * 16; })), out(n * kFloats);
    Buffer<long long> integers(n * kInts);
    for (int k = 0; k < 3; k++) LAUNCH(plain, blocks_for(n, 64), 64, in, out, integers, n);
    save(at("plain", n), out.get(), 2e-6);
    save(at("integers", n), integers.get());
    for (int k = 0; k < 3; k++) LAUNCH(transcendental, blocks_for(n, 64), 64, in, out, n);
    save(at("transcendental", n), out.get(), 2e-6, true);
  }
  return finish();
}
