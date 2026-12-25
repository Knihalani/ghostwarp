// radix_pairs.h - stable sort of (32-bit key, 32-bit value) pairs that fit into the L2 cache, on the scatter kernels of this module.
//
// A radix pass over two arrays writes two cache lines per element, and a core commits one line per cycle. Here a pair travels as one 64-bit word: the first
// pass packs the two arrays into words, the last one unpacks them, and every pass between moves half as many lines.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gw::asmkern {

constexpr size_t radix_pairs_scratch(size_t n) { return 16 * n + 64; }   // bytes

// Sorts by bits [lo, lo + bits) of the keys, in descending order if `reverse`; equal digits keep their order. The result is in b if result_in_b, else in a;
// the other pair of arrays keeps or loses its content. Returns false, with a unchanged and nothing sorted, if this method does not pay: no AVX-512, fewer than two
// digits that differ (one pass over the arrays is better then), or more than two passes over a bucket that does not fit into the L1 cache.
bool radix_pairs(uint32_t* a_keys, uint32_t* a_vals, uint32_t* b_keys, uint32_t* b_vals, size_t n, int lo, int bits, bool reverse, bool result_in_b, void* scratch);

}  // namespace gw::asmkern
