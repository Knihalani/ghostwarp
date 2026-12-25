// tune.h - which decomposition to use for a length. Private to src/fft.
//
// In this order: a choice measured earlier on this kind of machine (wisdom.inc, compiled in, or the file fft-wisdom.txt in the engine's cache directory), a
// measurement now if asked for (it is then remembered in the file), or the cost model of radix_plans().
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "fft/kernels.h"

namespace gw::fft {

struct BigChoice { std::vector<int> a, b; };             // class Big. No radices: not possible
struct LineChoice {                                     // a contiguous transform on one thread: class Row, or Big if big.a is not empty
  std::vector<int> radices;
  int prefetch = 0;
  BigChoice big;
  bool in_registers = false;                            // class Short
  bool possible() const { return !radices.empty() || !big.a.empty() || in_registers; }
};

LineChoice choose_line(int64_t n, bool dbl, bool measure);
std::vector<int> choose_col(int64_t n, bool dbl, bool measure);
Batch choose_batch(int64_t n, bool dbl, bool measure);  // many contiguous complex transforms
std::vector<BigChoice> big_plans(int64_t n, bool dbl, size_t max);  // worth trying, best estimate first
BigChoice choose_big(int64_t n, bool dbl, bool measure);

// Everything known, one choice per line, in the format of wisdom.inc.
std::string export_wisdom();

}  // namespace gw::fft
