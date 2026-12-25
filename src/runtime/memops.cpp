#include "runtime/memops.h"

#include <immintrin.h>

#include <algorithm>
#include <cstring>

#include "runtime/arena_internal.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

// Below 128 KB one core is as fast as four [measured in the prototype: 41 GB/s for 1 MB on one thread, 147 on four]. Above 8 MB streaming stores win,
// because the destination need not be read first: 66 against 49 GB/s at 64 MB.
constexpr size_t kParallel = 128u << 10, kStreaming = 8u << 20, kChunk = 256u << 10;

// Cuts [0, bytes) into chunks whose borders are cache lines of the destination, so that no line is written by two threads.
struct Cut {
  size_t bytes, chunk, first;        // first: length of chunk 0
  uint32_t count;
  Cut(uintptr_t dst, size_t n) : bytes(n), chunk(std::max(kChunk, (n / 60000 + 4095) & ~size_t(4095))) {
    first = std::min(n, chunk - dst % 64);
    count = 1 + uint32_t((n - first + chunk - 1) / chunk);
  }
  size_t begin(uint32_t i) const { return i == 0 ? 0 : std::min(bytes, first + (i - 1) * chunk); }
};

// dst is aligned to 32 bytes from the first full vector on. Ends with a fence, so the bytes are visible like ordinary stores.
void stream_copy(char* d, const char* s, size_t n) {
  const size_t head = std::min<size_t>(-uintptr_t(d) & 31, n);
  std::memcpy(d, s, head);
  size_t i = head;
  for (; i + 128 <= n; i += 128) {
    _mm_prefetch(s + i + 1024, _MM_HINT_T0);
    _mm_prefetch(s + i + 1088, _MM_HINT_T0);
    for (size_t j = i; j < i + 128; j += 32) {
      _mm256_stream_si256(reinterpret_cast<__m256i*>(d + j), _mm256_loadu_si256(reinterpret_cast<const __m256i*>(s + j)));
    }
  }
  _mm_sfence();
  std::memcpy(d + i, s + i, n - i);
}

// Writes the bytes [begin, end) of the repeated pattern. begin is a multiple of the element size.
void fill_pattern(char* d, uint32_t pattern, uint32_t value_bytes, size_t n, bool stream) {
  if (value_bytes == 1 && !stream) {
    std::memset(d, int(pattern & 0xff), n);
    return;
  }
  const size_t head = std::min<size_t>(-uintptr_t(d) & 31, n);  // a multiple of value_bytes, because d is aligned to that
  std::memcpy(d, &pattern, std::min<size_t>(head, 4));
  for (size_t i = 4; i < head; i++) d[i] = d[i - 4];
  const __m256i v = _mm256_set1_epi32(int(pattern));
  size_t i = head;
  if (stream) {
    for (; i + 32 <= n; i += 32) _mm256_stream_si256(reinterpret_cast<__m256i*>(d + i), v);
    _mm_sfence();
  } else {
    for (; i + 32 <= n; i += 32) _mm256_store_si256(reinterpret_cast<__m256i*>(d + i), v);
  }
  for (; i + 4 <= n; i += 4) std::memcpy(d + i, &pattern, 4);
  std::memcpy(d + i, &pattern, n - i);
}

// Runs body(begin, end) over the bytes, on the calling thread or on all slots.
template <class Body> Fault over_bytes(void* dst, size_t bytes, const Body& body) {
  if (bytes < kParallel) {
    struct One { const Body* body; size_t bytes; } one{&body, bytes};
    return run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t) {
      const One& o = *static_cast<One*>(c);
      (*o.body)(0, o.bytes);
    }, &one);
  }
  struct Many { const Body* body; Cut cut; } many{&body, Cut(uintptr_t(dst), bytes)};
  return parallel_for(many.cut.count, 1, [](void* c, uint32_t b, uint32_t e, uint32_t) {
    const Many& m = *static_cast<Many*>(c);
    (*m.body)(m.cut.begin(b), m.cut.begin(e));
  }, &many);
}

}  // namespace

Fault copy_memory(void* dst, const void* src, size_t bytes) {
  auto* d = static_cast<char*>(dst);
  auto* s = static_cast<const char*>(src);
  const bool stream = bytes >= kStreaming;
  return over_bytes(dst, bytes, [=](size_t b, size_t e) { stream ? stream_copy(d + b, s + b, e - b) : void(std::memcpy(d + b, s + b, e - b)); });
}

Fault copy_memory_2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height) {
  if (dpitch == width && spitch == width) return copy_memory(dst, src, width * height);
  struct Rows { char* d; const char* s; size_t dpitch, spitch, width, height, per; };
  Rows r{static_cast<char*>(dst), static_cast<const char*>(src), dpitch, spitch, width, height, height};
  const RegionFn fn = [](void* c, uint32_t b, uint32_t e, uint32_t) {
    const Rows& r = *static_cast<Rows*>(c);
    for (size_t y = b * r.per, end = std::min(r.height, e * r.per); y < end; y++) std::memcpy(r.d + y * r.dpitch, r.s + y * r.spitch, r.width);
  };
  if (width * height < kParallel) return run_inline(1, fn, &r);
  r.per = std::max({size_t(1), kChunk / width, height / 60000 + 1});
  return parallel_for(uint32_t((height + r.per - 1) / r.per), 1, fn, &r);
}

Fault set_memory(void* dst, uint32_t value, uint32_t value_bytes, size_t count) {
  const uint32_t pattern = value_bytes == 1 ? (value & 0xff) * 0x01010101u : value_bytes == 2 ? (value & 0xffff) * 0x00010001u : value;
  auto* d = static_cast<char*>(dst);
  const size_t bytes = count * value_bytes;
  const bool stream = bytes >= kStreaming;
  return over_bytes(dst, bytes, [=](size_t b, size_t e) { fill_pattern(d + b, pattern, value_bytes, e - b, stream); });
}

void fill_bytes(void* p, int value, size_t bytes) {
  if (bytes >= 4 * kParallel && !in_region() && !engine_lost() && try_lead()) {
    set_memory(p, uint32_t(value), 1, bytes);
    release_lead();
  } else {
    std::memset(p, value, bytes);
  }
}

}  // namespace gw::rt
