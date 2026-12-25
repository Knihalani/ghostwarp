#include "asmkern/radix_pairs.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

#include "asmkern/asmkern.h"

namespace gw::asmkern {

bool radix_pairs(uint32_t* a_keys, uint32_t* a_vals, uint32_t* b_keys, uint32_t* b_vals, size_t n, int lo, int bits, bool reverse, bool result_in_b, void* scratch) {
  constexpr int kMaxDigit = 12, kMaxPasses = 4;
  const Kernels& K = kernels();
  if (!K.scatter_pack || n < 256 || n > UINT32_MAX || bits > 32) return false;
  const int digit = std::clamp(int(std::bit_width(n)) - 2, 8, kMaxDigit);   // summing up the counters must stay cheap compared with moving n pairs
  if (bits <= digit) return false;
  const int passes = (bits + digit - 1) / digit, width = (bits + passes - 1) / passes;
  if (passes > 2 && n > 8192) return false;   // measured in the engine's sort: three passes of 11 bits are 3 to 6% slower than four of 8 bits over two arrays
  const uint32_t low = (1u << width) - 1, valid = bits == 32 ? ~0u : (1u << bits) - 1;

  uint32_t next[kMaxPasses][1 << kMaxDigit];
  for (int p = 0; p < passes; p++) std::memset(next[p], 0, (low + 1) * sizeof(uint32_t));
  for (size_t i = 0; i < n; i++) {
    uint32_t u = a_keys[i] >> lo & valid;
    for (int p = 0; p < passes; p++, u >>= width) next[p][u & low]++;
  }
  // Digits in which all keys agree need no pass.
  int todo[kMaxPasses], count = 0;
  for (int p = 0; p < passes; p++)
    if (next[p][(a_keys[0] >> lo & valid) >> (p * width) & low] != n) todo[count++] = p;
  if (count < 2) return false;

  uint64_t* from = reinterpret_cast<uint64_t*>((reinterpret_cast<uintptr_t>(scratch) + 63) & ~uintptr_t(63));
  uint64_t* to = from + n;
  for (int k = 0; k < count; k++) {
    uint32_t* const c = next[todo[k]];
    uint32_t sum = 0;
    if (reverse) for (uint32_t d = low + 1; d-- > 0;) sum += std::exchange(c[d], sum);
    else for (uint32_t d = 0; d <= low; d++) sum += std::exchange(c[d], sum);
    const uint64_t mask = uint64_t(low & (valid >> (todo[k] * width))) << (todo[k] * width + lo);
    if (k == 0) {
      K.scatter_pack(a_keys, a_vals, int64_t(n), mask, c, from);
    } else if (k < count - 1) {
      K.scatter_kv(from, int64_t(n), mask, c, to);
      std::swap(from, to);
    } else {
      K.scatter_unpack(from, int64_t(n), mask, c, result_in_b ? b_keys : a_keys, result_in_b ? b_vals : a_vals);
    }
  }
  return true;
}

}  // namespace gw::asmkern
