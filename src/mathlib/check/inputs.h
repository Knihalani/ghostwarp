// inputs.h - arguments for tests: special values, neighbourhoods of powers of two, and random numbers of several distributions.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <string_view>
#include <vector>

#include "mathlib/signature.h"

namespace gw::mathlib::check {

template <class T> std::vector<T> special_values() {
  using L = std::numeric_limits<T>;
  std::vector<T> v;
  for (T x : {T(0), L::denorm_min(), L::denorm_min() * 3, L::min() / 2, L::min(), L::max(), L::infinity(), L::quiet_NaN(), T(1), T(0.5), T(2), T(3), T(0.75), T(1.5),
              T(2.5), T(0.9999999), T(1.0000001), T(3.1415927), T(1.5707964), T(0.7853982), T(10), T(20), T(88.72284), T(-87.33655), T(103.97), T(709.7827), T(745.14),
              T(128), T(127.99999), T(149), T(150), T(1024), T(1074), T(1e10), T(1e22), T(8388608), T(8388609), T(4503599627370497.0), T(2147483648.0),
              T(9223372036854775808.0), T(9.2233714871512e18), T(1.1754943e-38), T(1e-20), T(1e-5), T(6.02e23)}) {
    v.push_back(x);
    v.push_back(-x);
  }
  return v;
}

// Random numbers for one argument. Reproducible.
template <class T> class Values {
 public:
  explicit Values(uint64_t seed) : rng_(seed), specials_(special_values<T>()) {}
  T next() {
    const uint64_t r = rng_();
    switch (r % 8) {
      case 0: return specials_[(r >> 8) % specials_.size()];
      case 1: { T x; const uint64_t bits = rng_(); std::memcpy(&x, &bits, sizeof x); return x; }  // any bit pattern
      case 2: case 3: return uniform(-1, 1);
      case 4: return uniform(-10, 10);
      case 5: return uniform(-100, 100);
      case 6: return std::ldexp(uniform(-1, 1), int(r >> 8 & 63) - 32);
      default: return T(int((r >> 8) % 41) - 20) / 2;                                              // integers and halves
    }
  }
  int32_t next_int(std::string_view function) {
    const uint64_t r = rng_();
    if (function.starts_with("jn") || function.starts_with("yn")) return int32_t((r >> 8) % 60) - 5;  // the run time grows with the order
    constexpr int32_t kExtremes[] = {INT32_MIN, INT32_MAX, -INT32_MAX, 1000000, -1000000, 2200, -2200};
    return r % 8 == 0 ? kExtremes[(r >> 8) % 7] : r % 8 < 4 ? int32_t((r >> 8) % 11) : int32_t((r >> 8) % 401) - 200;
  }
  uint64_t bits() { return rng_(); }

 private:
  T uniform(double low, double high) { return T(std::uniform_real_distribution<double>(low, high)(rng_)); }
  std::mt19937_64 rng_;
  std::vector<T> specials_;
};

}  // namespace gw::mathlib::check
