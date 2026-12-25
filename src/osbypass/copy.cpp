// Choice of the route set, the AVX2 set, and the reference versions.
#include "osbypass/copy.h"

#include <immintrin.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>

#include "osbypass/copy_kernels.h"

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

uint32_t rotated(uint32_t pattern, size_t by) { return __builtin_rotateright32(pattern, uint32_t(by % 4) * 8); }

void fill_small(char* d, uint32_t pattern, size_t n) {
  for (size_t i = 0; i < n; i++) d[i] = char(pattern >> (i % 4 * 8));
}

}  // namespace

void copy_cached_avx2(char* d, const char* s, size_t n) noexcept { std::memcpy(d, s, n); }

void copy_stream_avx2(char* d, const char* s, size_t n) noexcept {
  const size_t head = std::min<size_t>(-uintptr_t(d) & 63, n);
  std::memcpy(d, s, head);
  size_t i = head;
  for (; i + 64 <= n; i += 64) {
    _mm_prefetch(s + i + 1024, _MM_HINT_T0);
    const __m256i a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s + i));
    const __m256i b = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s + i + 32));
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i), a);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i + 32), b);
  }
  _mm_sfence();
  std::memcpy(d + i, s + i, n - i);
}

void fill_cached_avx2(char* d, uint32_t pattern, size_t n) noexcept {
  const size_t head = std::min<size_t>(-uintptr_t(d) & 31, n);
  fill_small(d, pattern, head);
  pattern = rotated(pattern, head);
  const __m256i v = _mm256_set1_epi32(int(pattern));
  size_t i = head;
  for (; i + 32 <= n; i += 32) _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
  fill_small(d + i, pattern, n - i);
}

void fill_stream_avx2(char* d, uint32_t pattern, size_t n) noexcept {
  const size_t head = std::min<size_t>(-uintptr_t(d) & 63, n);
  fill_small(d, pattern, head);
  pattern = rotated(pattern, head);
  const __m256i v = _mm256_set1_epi32(int(pattern));
  size_t i = head;
  for (; i + 64 <= n; i += 64) {
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i), v);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i + 32), v);
  }
  _mm_sfence();
  fill_small(d + i, pattern, n - i);
}

namespace {
size_t cache_bytes(int name, size_t otherwise) noexcept {
  const long n = sysconf(name);
  return n > 0 ? size_t(n) : otherwise;
}
}  // namespace

// Measured on Emerald Rapids (2 MB L2 per core, large shared L3) with 1 and 4 threads. A copy reads two lines and writes one per line with ordinary stores, so
// streaming wins as soon as both arrays together leave the L2 caches. A fill has nothing else to read. If the old contents are in L3, ordinary stores are 1.4 times faster
// than streaming; if they are not, 2 times slower. Nobody knows which it is, so the border is where the loss is still small.
Route copy_route(size_t bytes, unsigned threads) noexcept {
  static const size_t l2 = cache_bytes(_SC_LEVEL2_CACHE_SIZE, 1u << 20), l3 = cache_bytes(_SC_LEVEL3_CACHE_SIZE, 32u << 20);
  return bytes * 2 <= l2 * threads ? Route::Cached : bytes * 2 <= l3 ? Route::Stream : Route::Far;
}
Route fill_route(size_t bytes, unsigned threads) noexcept {
  static const size_t l2 = cache_bytes(_SC_LEVEL2_CACHE_SIZE, 1u << 20);
  return bytes <= 2 * l2 * threads ? Route::Cached : Route::Stream;
}

void copy(Route route, void* dst, const void* src, size_t n) noexcept {
  using F = void (*)(char*, const char*, size_t) noexcept;
  static constexpr F f[2][3] = {{copy_cached_avx2, copy_stream_avx2, copy_stream_avx2}, {copy_cached_avx512, copy_stream_avx512, copy_far_avx512}};
  f[has_avx512()][int(route)](static_cast<char*>(dst), static_cast<const char*>(src), n);
}
void fill(Route route, void* dst, uint32_t pattern, size_t n) noexcept {
  using F = void (*)(char*, uint32_t, size_t) noexcept;
  static constexpr F f[2][3] = {{fill_cached_avx2, fill_stream_avx2, fill_stream_avx2}, {fill_cached_avx512, fill_stream_avx512, fill_stream_avx512}};
  f[has_avx512()][int(route)](static_cast<char*>(dst), pattern, n);
}

void copy_reference(void* d, const void* s, size_t n) noexcept {
  for (size_t i = 0; i < n; i++) static_cast<char*>(d)[i] = static_cast<const char*>(s)[i];
}
void fill_reference(void* d, uint32_t pattern, size_t n) noexcept { fill_small(static_cast<char*>(d), pattern, n); }

}  // namespace gw::os
