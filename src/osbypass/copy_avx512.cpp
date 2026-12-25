// The AVX-512 routes. Compiled for avx512base: nothing but these four functions may leave this file (base/cpu.h).
#include <immintrin.h>

#include "osbypass/copy_kernels.h"

namespace gw::os {
namespace {
inline __m512i get(const char* p) { return _mm512_loadu_si512(p); }
inline void put(char* p, __m512i v) { _mm512_storeu_si512(p, v); }
inline void stream(char* p, __m512i v) { _mm512_stream_si512(reinterpret_cast<__m512i*>(p), v); }
inline __mmask64 first(size_t n) { return _bzhi_u64(~0ull, unsigned(n)); }   // n <= 64
// 0..64 bytes. Bytes that the mask excludes are neither read nor written, and do not fault.
inline void copy_part(char* d, const char* s, size_t n) { _mm512_mask_storeu_epi8(d, first(n), _mm512_maskz_loadu_epi8(first(n), s)); }
inline void fill_part(char* d, __m512i v, size_t n) { _mm512_mask_storeu_epi8(d, first(n), v); }
inline __m512i pattern_at(unsigned pattern, size_t offset) { return _mm512_set1_epi32(int(__builtin_rotateright32(pattern, unsigned(offset % 4) * 8))); }
}  // namespace

void copy_cached_avx512(char* d, const char* s, size_t n) noexcept {
  if (n <= 64) return copy_part(d, s, n);
  put(d, get(s));
  size_t i = 64 - (reinterpret_cast<unsigned long>(d) & 63);
  for (; i + 256 <= n; i += 256) {
    const __m512i a = get(s + i), b = get(s + i + 64), c = get(s + i + 128), e = get(s + i + 192);
    put(d + i, a), put(d + i + 64, b), put(d + i + 128, c), put(d + i + 192, e);
  }
  for (; i + 64 <= n; i += 64) put(d + i, get(s + i));
  copy_part(d + i, s + i, n - i);
}

// The body of a streaming copy from offset i on, d + i aligned; ends with the fence.
static void stream_rest(char* d, const char* s, size_t n, size_t i) {
  for (; i + 256 <= n; i += 256) {
    for (size_t k = 0; k < 256; k += 64) _mm_prefetch(s + i + 1024 + k, _MM_HINT_T0);   // past the end is harmless
    const __m512i a = get(s + i), b = get(s + i + 64), c = get(s + i + 128), e = get(s + i + 192);
    stream(d + i, a), stream(d + i + 64, b), stream(d + i + 128, c), stream(d + i + 192, e);
  }
  for (; i + 64 <= n; i += 64) stream(d + i, get(s + i));
  _mm_sfence();
  copy_part(d + i, s + i, n - i);
}

void copy_stream_avx512(char* d, const char* s, size_t n) noexcept {
  if (n < 128) return copy_cached_avx512(d, s, n);
  const size_t head = -reinterpret_cast<unsigned long>(d) & 63;
  copy_part(d, s, head);
  stream_rest(d, s, n, head);
}

// Four pages side by side: when everything comes from DRAM, four open rows and four prefetcher streams beat one stream with software prefetch.
void copy_far_avx512(char* d, const char* s, size_t n) noexcept {
  if (n < 32768) return copy_stream_avx512(d, s, n);
  size_t i = -reinterpret_cast<unsigned long>(d) & 63;
  copy_part(d, s, i);
  for (; i + 16384 <= n; i += 16384) {
    for (size_t j = i; j < i + 4096; j += 128) {
      for (size_t p = j; p < j + 16384; p += 4096) {
        const __m512i a = get(s + p), b = get(s + p + 64);
        stream(d + p, a), stream(d + p + 64, b);
      }
    }
  }
  stream_rest(d, s, n, i);
}

void fill_cached_avx512(char* d, uint32_t pattern, size_t n) noexcept {
  if (n <= 64) return fill_part(d, pattern_at(pattern, 0), n);
  put(d, pattern_at(pattern, 0));
  size_t i = 64 - (reinterpret_cast<unsigned long>(d) & 63);
  const __m512i v = pattern_at(pattern, i);
  for (; i + 256 <= n; i += 256) put(d + i, v), put(d + i + 64, v), put(d + i + 128, v), put(d + i + 192, v);
  for (; i + 64 <= n; i += 64) put(d + i, v);
  fill_part(d + i, v, n - i);
}

// Always four pages side by side. A single stream of streaming stores is 1.5 to 2 times slower as long as the old contents are in some cache.
void fill_stream_avx512(char* d, uint32_t pattern, size_t n) noexcept {
  if (n < 128) return fill_cached_avx512(d, pattern, n);
  size_t i = -reinterpret_cast<unsigned long>(d) & 63;
  fill_part(d, pattern_at(pattern, 0), i);
  const __m512i v = pattern_at(pattern, i);
  for (; i + 16384 <= n; i += 16384) {
    for (char *p = d + i, *end = p + 4096; p < end; p += 64) stream(p, v), stream(p + 4096, v), stream(p + 8192, v), stream(p + 12288, v);
  }
  for (; i + 64 <= n; i += 64) stream(d + i, v);
  _mm_sfence();
  fill_part(d + i, v, n - i);
}

}  // namespace gw::os
