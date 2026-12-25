// The AVX-512 fills. Compiled for avx512base: nothing but these two functions may leave this file (base/cpu.h).
#include <immintrin.h>

#include "osbypass/fill_kernels.h"

namespace gw::os {
namespace {
inline void put(char* p, __m512i v) { _mm512_storeu_si512(p, v); }
inline void stream(char* p, __m512i v) { _mm512_stream_si512(reinterpret_cast<__m512i*>(p), v); }
// 0..64 bytes. Bytes that the mask excludes are not written and do not fault.
inline void put_part(char* d, __m512i v, size_t n) { _mm512_mask_storeu_epi8(d, _bzhi_u64(~0ull, unsigned(n)), v); }
inline __m512i pattern_at(unsigned pattern, size_t offset) { return _mm512_set1_epi32(int(__builtin_rotateright32(pattern, unsigned(offset % 4) * 8))); }
}  // namespace

void fill_cached_avx512(char* d, uint32_t pattern, size_t n) noexcept {
  if (n <= 64) return put_part(d, pattern_at(pattern, 0), n);
  put(d, pattern_at(pattern, 0));
  size_t i = 64 - (reinterpret_cast<unsigned long>(d) & 63);
  const __m512i v = pattern_at(pattern, i);
  for (; i + 256 <= n; i += 256) put(d + i, v), put(d + i + 64, v), put(d + i + 128, v), put(d + i + 192, v);
  for (; i + 64 <= n; i += 64) put(d + i, v);
  put_part(d + i, v, n - i);
}

// Four pages side by side. A single stream of streaming stores is 1.5 to 2 times slower as long as the old contents are in some cache.
void fill_stream_avx512(char* d, uint32_t pattern, size_t n) noexcept {
  if (n < 128) return fill_cached_avx512(d, pattern, n);
  size_t i = -reinterpret_cast<unsigned long>(d) & 63;
  put_part(d, pattern_at(pattern, 0), i);
  const __m512i v = pattern_at(pattern, i);
  for (; i + 16384 <= n; i += 16384) {
    for (char *p = d + i, *end = p + 4096; p < end; p += 64) stream(p, v), stream(p + 4096, v), stream(p + 8192, v), stream(p + 12288, v);
  }
  for (; i + 64 <= n; i += 64) stream(d + i, v);
  _mm_sfence();
  put_part(d + i, v, n - i);
}

}  // namespace gw::os
