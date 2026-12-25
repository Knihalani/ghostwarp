// arena.h - device memory and engine scratch memory. FROZEN CONTRACT. Module: runtime.
//
// One reserved address window holds all device allocations, so classifying a pointer and finding its allocation are O(1). Bases are at least 256-byte
// aligned (512 above 128 KB) and coloured to avoid 4K aliasing between arrays. At least 256 bytes after every allocation stay unused, so that neighbours never
// share a cache line and an end pointer never belongs to the next allocation. Nobody may read those bytes: with GW_GUARD=1 allocations end at an unmapped
// page. Memory is backed by 2 MB pages where the system allows it.
#pragma once
#include <cstddef>
#include <cstdint>

#include "base/status.h"
#include "base/types.h"

namespace gw::rt {

// GW_MEM_* flags. Null if over the limit. Memory freed and reused is NOT cleared unless GW_MEM_ZERO is given.
void* arena_alloc(size_t bytes, uint32_t flags = 0);
// Immediate release: the caller guarantees that nothing pending uses it. (Device::free_async is the ordered version.) False: not an allocation base.
bool arena_free(void* p);

// Internal flag in AllocInfo::flags: the host kept a pointer (GW_HOST_KEEP) and may write through it whenever it may touch managed memory.
inline constexpr uint32_t kEscaped = 1u << 31;
// The host may change these bytes without the engine noticing: the ledger knows nothing about them, ever.
constexpr bool host_writable(uint32_t flags) { return (flags & (GW_MEM_HOST | GW_MEM_MANAGED | kEscaped)) != 0; }

struct AllocInfo { Range range; uint32_t flags; uint64_t id; };  // id: unique per allocation, never reused
// Allocation containing p, including registered memory; false if unknown. Lock-free for device memory.
bool arena_find(uintptr_t p, AllocInfo* out);
Range arena_range(uintptr_t p);      // {0,0} if unknown. Matches analysis::FindAllocation
// Add flags (kEscaped) to the allocation containing p, until it is freed.
void arena_mark(uintptr_t p, uint32_t flags);

// Foreign memory. flags: GW_MEM_HOST for memory registered by the user; GW_MEM_DEVICE or GW_MEM_MANAGED for module variables in host storage, which the host touches
// only by the rules of that kind. Registrations are counted. Overlapping ones of one kind merge into one allocation, their union, which exists until the last of
// them is gone; GW_ERROR_INVALID_VALUE if kinds differ.
gwResult arena_register(void* p, size_t bytes, uint32_t flags);
gwResult arena_unregister(void* p);  // p as registered. Immediate: Device::unregister_async is the ordered version

struct ArenaStats { uint64_t live, cached, limit, peak; uint64_t host_allocations; };  // host_allocations: live ones with GW_MEM_HOST
ArenaStats arena_stats();

// Temporary memory for one operation (packing buffers, privatised arrays, shadow copies): huge-page backed, coloured, recycled between operations,
// contents unspecified. Outside the device window. Not for use inside regions. Counted against the limit.
class ScratchLease {
 public:
  ScratchLease() = default;
  explicit ScratchLease(size_t bytes);  // data() == nullptr on failure
  ScratchLease(ScratchLease&& o) noexcept;
  ScratchLease& operator=(ScratchLease&& o) noexcept;
  ~ScratchLease();
  void* data() const { return p_; }
  size_t size() const { return n_; }

 private:
  void* p_ = nullptr;
  size_t n_ = 0;
};

}  // namespace gw::rt
