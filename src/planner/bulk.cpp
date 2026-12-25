#include "planner/bulk.h"

#include <immintrin.h>

#include <algorithm>
#include <cstring>

#include "base/cpu.h"

namespace gw::planner {
namespace {

constexpr size_t kChunk = 256 << 10;         // unit of distribution
constexpr size_t kParallelFrom = 64 << 10;   // shorter copies run on the calling thread
constexpr size_t kMaxChunks = 65535;

// Copies whole vectors past the caches. dst must be 32-byte aligned and n a multiple of 128.
void stream_copy(char* dst, const char* src, size_t n) {
  for (size_t i = 0; i < n; i += 128) {
    const __m256i a = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i));
    const __m256i b = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i + 32));
    const __m256i c = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i + 64));
    const __m256i d = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i + 96));
    _mm256_stream_si256(reinterpret_cast<__m256i*>(dst + i), a);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(dst + i + 32), b);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(dst + i + 64), c);
    _mm256_stream_si256(reinterpret_cast<__m256i*>(dst + i + 96), d);
  }
}

void copy_piece(char* dst, const char* src, size_t n, bool streaming) {
  if (!streaming || n < 4096) {
    std::memcpy(dst, src, n);
    return;
  }
  const size_t head = -uintptr_t(dst) & 63;
  std::memcpy(dst, src, head);
  const size_t body = (n - head) & ~size_t(127);
  stream_copy(dst + head, src + head, body);
  std::memcpy(dst + head + body, src + head + body, n - head - body);
}

void set_piece(char* dst, uint32_t value, uint32_t value_bytes, size_t n, bool streaming) {
  if (value_bytes == 1 && !streaming) {
    std::memset(dst, int(value & 0xff), n);
    return;
  }
  const uint32_t pattern = value_bytes == 1 ? (value & 0xff) * 0x01010101u : value_bytes == 2 ? (value & 0xffff) * 0x00010001u : value;
  // An element boundary is wherever dst is, so the pattern has to be rotated only for the bytes in front of the first aligned vector.
  size_t i = 0;
  auto bytewise = [&](size_t end) {
    for (; i < end; i++) dst[i] = char(pattern >> (8 * (i % 4)));
  };
  const size_t to_aligned = std::min(n, size_t(-uintptr_t(dst) & 31));
  bytewise(to_aligned);
  const uint32_t rot = 8 * uint32_t(i % 4);
  const __m256i v = _mm256_set1_epi32(int(rot ? pattern >> rot | pattern << (32 - rot) : pattern));
  if (streaming) for (; i + 32 <= n; i += 32) _mm256_stream_si256(reinterpret_cast<__m256i*>(dst + i), v);
  else for (; i + 32 <= n; i += 32) _mm256_store_si256(reinterpret_cast<__m256i*>(dst + i), v);
  bytewise(n);
}

// Runs fn(first_byte, last_byte) over [0, bytes) in chunks. fn must not own anything: it may be unwound.
template <class F> rt::Fault for_bytes(size_t bytes, size_t unit, const F& fn) {
  struct Ctx { const F* fn; size_t bytes, chunk; } c{&fn, bytes, std::max(kChunk, (bytes + kMaxChunks - 1) / kMaxChunks)};
  c.chunk = (c.chunk + unit - 1) / unit * unit;
  auto body = [](void* p, uint32_t b, uint32_t e, uint32_t) {
    const Ctx& x = *static_cast<Ctx*>(p);
    (*x.fn)(b * x.chunk, std::min(x.bytes, e * x.chunk));
  };
  const uint32_t chunks = uint32_t((bytes + c.chunk - 1) / c.chunk);
  if (bytes < kParallelFrom) return rt::run_inline(chunks, body, &c);
  return rt::parallel_for(chunks, 1, body, &c);
}

}  // namespace

size_t streaming_threshold() {
  static const size_t bytes = 2 * size_t(cpu().l2) * rt::num_slots();
  return bytes;
}

rt::Fault bulk_copy(void* dst, const void* src, size_t bytes) {
  if (!bytes || dst == src) return rt::kNoFault;
  char* d = static_cast<char*>(dst);
  const char* s = static_cast<const char*>(src);
  if (d < s + bytes && s < d + bytes) {  // overlapping: serial, in the right direction
    return for_bytes(1, 1, [=](size_t, size_t) { std::memmove(d, s, bytes); });
  }
  const bool streaming = bytes >= streaming_threshold();
  return for_bytes(bytes, 64, [=](size_t b, size_t e) {
    copy_piece(d + b, s + b, e - b, streaming);
    if (streaming) _mm_sfence();
  });
}

rt::Fault bulk_copy2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height) {
  if (!width || !height) return rt::kNoFault;
  if (width == dpitch && width == spitch) return bulk_copy(dst, src, width * height);
  char* d = static_cast<char*>(dst);
  const char* s = static_cast<const char*>(src);
  const size_t dend = dpitch * (height - 1) + width, send = spitch * (height - 1) + width;
  if (d < s + send && s < d + dend) {  // rows that overlap each other have no defined result on a GPU either: keep the order of a simple loop
    return for_bytes(1, 1, [=](size_t, size_t) { for (size_t y = 0; y < height; y++) std::memmove(d + y * dpitch, s + y * spitch, width); });
  }
  return for_bytes(width * height, width, [=](size_t b, size_t e) {
    for (size_t y = b / width; y < e / width; y++) std::memcpy(d + y * dpitch, s + y * spitch, width);
  });
}

rt::Fault bulk_set(void* dst, uint32_t value, uint32_t value_bytes, size_t count) {
  const size_t bytes = count * value_bytes;
  if (!bytes) return rt::kNoFault;
  char* d = static_cast<char*>(dst);
  const bool streaming = bytes >= streaming_threshold();
  return for_bytes(bytes, 64, [=](size_t b, size_t e) {
    set_piece(d + b, value, value_bytes, e - b, streaming);
    if (streaming) _mm_sfence();
  });
}

}  // namespace gw::planner
