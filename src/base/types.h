// types.h - plain value types shared by every module. FROZEN CONTRACT. Header-only, no LLVM.
#pragma once
#include <cstddef>
#include <cstdint>

#include "ghostwarp/ghostwarp.h"

namespace gw {

struct Dim3 {
  uint32_t x = 1, y = 1, z = 1;
  constexpr Dim3() = default;
  constexpr Dim3(uint32_t x_, uint32_t y_ = 1, uint32_t z_ = 1) : x(x_), y(y_), z(z_) {}
  constexpr Dim3(gwDim3 d) : x(d.x), y(d.y), z(d.z) {}
  constexpr uint64_t count() const { return uint64_t(x) * y * z; }
  constexpr uint32_t operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
  constexpr bool operator==(const Dim3&) const = default;
};

// Half-open box of global thread ids. gid = ctaid * ntid + tid, per axis. Global ids need more than 32 bits only for launches
// that no CPU finishes; the engine refuses launches with more than 2^31 threads along one axis (GW_ERROR_INVALID_CONFIGURATION).
struct Box3 {
  uint32_t lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
  constexpr bool empty() const { return lo[0] >= hi[0] || lo[1] >= hi[1] || lo[2] >= hi[2]; }
  constexpr uint64_t count() const { return empty() ? 0 : uint64_t(hi[0] - lo[0]) * (hi[1] - lo[1]) * (hi[2] - lo[2]); }
  constexpr bool operator==(const Box3&) const = default;
};

// Linear orders used everywhere: x fastest, then y, then z.
//   block index b = bx + grid.x * (by + grid.y * bz)
//   thread index inside a block t = tx + block.x * (ty + block.y * tz);  warp = t / 32, lane = t % 32
//   global linear thread index = b * threads_per_block + t

// An address range [lo, hi).
struct Range {
  uintptr_t lo = 0, hi = 0;
  constexpr size_t size() const { return hi > lo ? hi - lo : 0; }
  constexpr bool overlaps(const Range& o) const { return lo < o.hi && o.lo < hi; }
  constexpr bool contains(const Range& o) const { return lo <= o.lo && o.hi <= hi; }
  constexpr bool operator==(const Range&) const = default;
};

// Scalar machine types of kernels, summaries and library kernels.
enum class Ty : uint8_t { I1, I8, I16, I32, I64, F16, BF16, F32, F64 };
constexpr uint32_t size_of(Ty t) { constexpr uint8_t n[] = {1, 1, 2, 4, 8, 2, 2, 4, 8}; return n[uint8_t(t)]; }
constexpr bool is_float(Ty t) { return t >= Ty::F16; }

// 64-bit mixing hash for cache keys (not for hostile input). Stable across runs and machines: disk-cache keys use it.
constexpr uint64_t mix64(uint64_t h) { h ^= h >> 32; h *= 0xE9846AF9B1A615Dull; h ^= h >> 32; h *= 0xE9846AF9B1A615Dull; h ^= h >> 28; return h; }
constexpr uint64_t hash_combine(uint64_t seed, uint64_t v) { return mix64(seed + 0x9E3779B97F4A7C15ull + v); }
uint64_t hash_bytes(const void* p, size_t n, uint64_t seed = 0);

}  // namespace gw
