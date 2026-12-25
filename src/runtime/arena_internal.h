// arena_internal.h - what arena, registrations, scratch memory and ledger share. Private to src/runtime.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "runtime/arena.h"

namespace gw::rt {

// One counter numbers allocations and writes, so an allocation id is newer than every write to memory that was at the same address before. The ledger relies on it.
inline std::atomic<uint64_t> g_last_stamp{0};
inline uint64_t new_stamp() { return g_last_stamp.fetch_add(1, std::memory_order_relaxed) + 1; }

// Memory accounting for everything that GW_MEM_LIMIT covers.
bool charge_memory(size_t bytes);    // false: over the limit. May give cached memory back to the system
void discharge_memory(size_t bytes);

// More internal flags in AllocInfo::flags, next to kEscaped.
inline constexpr uint32_t kDying = 1u << 30;       // a free has been submitted
inline constexpr uint32_t kRegistered = 1u << 29;  // foreign memory, not from the arena

Range arena_window();                // where all allocations of the arena are
uint64_t arena_managed_allocations();  // how many GW_MEM_MANAGED allocations there are
// Adds flags to the allocation that contains p and returns the flags it had. ~0u if there is none.
uint32_t arena_fetch_mark(uintptr_t p, uint32_t flags);

// Registered memory (registry.cpp).
bool registry_find(uintptr_t p, AllocInfo* out);
uint32_t registry_fetch_mark(uintptr_t p, uint32_t flags);
uint64_t registry_host_allocations();
// For Device::unregister_async: finds errors at submission, and marks one registration of p. arena_unregister removes it when the log gets there.
gwResult registry_begin_unregister(void* p);

size_t trim_scratch();               // unmaps cached scratch memory, returns the number of bytes

// Fills memory with a byte, with all slots if it is large and nobody else is leading.
void fill_bytes(void* p, int value, size_t bytes);

}  // namespace gw::rt
