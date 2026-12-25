// Choice between cached and streaming stores, and the AVX2 versions.
#include "osbypass/fill.h"

#include <immintrin.h>
#include <unistd.h>

#include <algorithm>

#include "osbypass/fill_kernels.h"

namespace gw::os {
namespace {

bool has_avx512() noexcept {          // CPU and operating system. No lazy initialisation with a lock: malloc may be the caller
  static int known = 0;               // 0 unknown, 1 no, 2 yes. Racing threads compute the same value
  int k = __atomic_load_n(&known, __ATOMIC_RELAXED);
  if (!k) {
    __builtin_cpu_init();
    k = __builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") && __builtin_cpu_supports("avx512vl") ? 2 : 1;
    __atomic_store_n(&known, k, __ATOMIC_RELAXED);
  }
  return k == 2;
}

void fill_small(char* d, uint32_t pattern, size_t n) {
  for (size_t i = 0; i < n; i++) d[i] = char(pattern >> (i % 4 * 8));
}
__m256i pattern_at(uint32_t pattern, size_t offset) { return _mm256_set1_epi32(int(__builtin_rotateright32(pattern, uint32_t(offset % 4) * 8))); }

}  // namespace

void fill_cached_avx2(char* d, uint32_t pattern, size_t n) noexcept {
  size_t i = std::min<size_t>(-uintptr_t(d) & 31, n);
  fill_small(d, pattern, i);
  const __m256i v = pattern_at(pattern, i);
  for (; i + 32 <= n; i += 32) _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
  for (; i < n; i++) d[i] = char(pattern >> (i % 4 * 8));
}

void fill_stream_avx2(char* d, uint32_t pattern, size_t n) noexcept {
  size_t i = std::min<size_t>(-uintptr_t(d) & 63, n);
  fill_small(d, pattern, i);
  const __m256i v = pattern_at(pattern, i);
  for (; i + 64 <= n; i += 64) {
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i), v);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i + 32), v);
  }
  _mm_sfence();
  for (; i < n; i++) d[i] = char(pattern >> (i % 4 * 8));
}

// Measured on Emerald Rapids (2 MB L2 per core, large shared L3) with 1 and 4 threads. Up to the size of the L2 caches ordinary stores win, from L3 size on
// streaming. In between it depends on where the old contents are: in L3, ordinary stores are 1.4 times faster; in memory, 2 times slower. Nobody knows which, so the
// border is where the loss is still small.
bool fill_streams(size_t bytes, unsigned threads) noexcept {
  static const long l2 = sysconf(_SC_LEVEL2_CACHE_SIZE);
  return bytes > 2 * size_t(l2 > 0 ? l2 : 1 << 20) * threads;
}

void fill(void* dst, uint32_t pattern, size_t n, bool stream) noexcept {
  auto* d = static_cast<char*>(dst);
  if (has_avx512()) return stream ? fill_stream_avx512(d, pattern, n) : fill_cached_avx512(d, pattern, n);
  return stream ? fill_stream_avx2(d, pattern, n) : fill_cached_avx2(d, pattern, n);
}

}  // namespace gw::os
