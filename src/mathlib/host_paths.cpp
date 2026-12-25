#include "mathlib/host_paths.h"

#include <cfloat>
#include <cmath>
#include <cstring>

#include "mathlib/device/device.h"

// ---- the functions ----------------------------------------------------------------------------------------------------------------------------------------------

namespace gwm {

double libm_fmod(double x, double y) { return std::fmod(x, y); }
double libm_remainder(double x, double y) {
  const double r = std::remainder(x, y);
  return r == 0 ? std::copysign(r, x) : r;  // glibc returns zeros of either sign for subnormal y
}
int32_t libm_remquo(double x, double y) {
  if (!(std::isfinite(x) && y == y && y != 0)) return 0;
  int q;
  std::remquo(x, y, &q);
  return q < 0 ? -(-q & 7) : q & 7;
}
double sin_huge(double x) { return std::sin(x); }
double cos_huge(double x) { return std::cos(x); }
double tan_huge(double x) { return std::tan(x); }

namespace {

using Wide = long double;
constexpr Wide kPi = 3.14159265358979323846264338327950288L;

Wide bessel_i(int n, Wide x) {
  const Wide a = std::fabs(x);
  Wide sum;
  if (a < 40) {                                      // power series
    Wide term = n ? a / 2 : 1;
    sum = term;
    for (int k = 1; k < 200 && term > sum * 1e-21L; k++) sum += term *= (a / 2) * (a / 2) / (Wide(k) * (k + n));
  } else {                                           // asymptotic series
    if (std::isinf(a)) return n ? x : a;
    Wide term = 1;
    sum = 1;
    for (int k = 1; k < 40 && std::fabs(term) > 1e-21L; k++) sum += term *= -(4.0L * n * n - (2.0L * k - 1) * (2 * k - 1)) / (k * 8 * a);
    const Wide half = std::exp(a / 2);
    sum = sum / std::sqrt(2 * kPi * a) * half * half;
  }
  return n && x < 0 ? -sum : sum;
}

}  // namespace

float host_cyl_bessel_i0f(float x) { return float(bessel_i(0, x)); }
float host_cyl_bessel_i1f(float x) { return float(bessel_i(1, x)); }
double host_cyl_bessel_i0(double x) { return double(bessel_i(0, x)); }
double host_cyl_bessel_i1(double x) { return double(bessel_i(1, x)); }
// tgamma: C gives inf for +-0 with the sign of zero and NaN for negative integers, as CUDA does.
double host_tgamma(double x) { return double(tgammal(x)); }
double host_lgamma(double x) { int sign; return double(lgammal_r(x, &sign)); }
float host_j0f(float x) { return float(::j0(double(x))); }
float host_j1f(float x) { return float(::j1(double(x))); }
float host_y0f(float x) { return x < 0 ? NAN : float(::y0(double(x))); }
float host_y1f(float x) { return x < 0 ? NAN : float(::y1(double(x))); }
double host_j0(double x) { return double(j0l(x)); }
double host_j1(double x) { return double(j1l(x)); }
double host_y0(double x) { return x < 0 ? NAN : double(y0l(x)); }
double host_y1(double x) { return x < 0 ? NAN : double(y1l(x)); }
// The fp64 versions of the C library lose hundreds of ulp near zeros of the functions; long double keeps the bound. CUDA returns NaN for negative orders.
// Beyond order 1100 and e |x| the value is below 2^-1100, or above 2^1100; the recurrences of the C library would take a step per order.
bool far_from_zeros(int32_t n, double x) { return n > 1100 && n > 2.8 * std::fabs(x); }
double host_jn(int32_t n, double x) { return n < 0 ? NAN : far_from_zeros(n, x) ? (n % 2 ? x * 0.0 : 0.0) : double(jnl(n, x)); }
double host_yn(int32_t n, double x) { return n < 0 || x < 0 ? NAN : far_from_zeros(n, x) ? -INFINITY : double(ynl(n, x)); }
float host_jnf(int32_t n, float x) { return float(host_jn(n, double(x))); }
float host_ynf(int32_t n, float x) { return float(host_yn(n, double(x))); }

}  // namespace gwm

// ---- lane loops ---------------------------------------------------------------------------------------------------------------------------------------------------------

namespace gw::mathlib {
namespace {

template <class T> T load(const char* p) { T v; std::memcpy(&v, p, sizeof v); return v; }

template <class R, class... A, size_t... I>
void run_lanes(R (*fn)(A...), char* data, uint64_t mask, std::index_sequence<I...>) {
  for (; mask; mask &= mask - 1) {
    char* lane = data + __builtin_ctzll(mask) * kHostSlotBytes;
    const R r = fn(load<A>(lane + I * kHostLanes * kHostSlotBytes)...);
    std::memcpy(lane, &r, sizeof r);
  }
}
template <class R, class... A> constexpr size_t arity(R (*)(A...)) { return sizeof...(A); }
template <auto fn> void lane_loop(void* data, uint64_t mask) {
  run_lanes(fn, static_cast<char*>(data), mask, std::make_index_sequence<arity(fn)>());
}
#define GWM_SYMBOL(name) Symbol{"gwhost_" #name, reinterpret_cast<void*>(&lane_loop<&gwm::name>)},
#define GWM_INTERIM_SYMBOL1(T, name) GWM_SYMBOL(host_##name)
#define GWM_INTERIM_SYMBOL2(T, name, A, B) GWM_SYMBOL(host_##name)
const Symbol kSymbols[] = {
    GWM_SYMBOL(libm_fmod) GWM_SYMBOL(libm_remainder) GWM_SYMBOL(libm_remquo) GWM_SYMBOL(sin_huge) GWM_SYMBOL(cos_huge) GWM_SYMBOL(tan_huge)
    GWM_INTERIM_LIST1(GWM_INTERIM_SYMBOL1) GWM_INTERIM_LIST2(GWM_INTERIM_SYMBOL2)};

}  // namespace
std::span<const Symbol> host_loops() { return kSymbols; }
}  // namespace gw::mathlib
