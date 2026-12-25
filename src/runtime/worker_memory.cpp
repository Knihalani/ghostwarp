// What a slot owns: shared, frame and scratch memory, and the AMX tile configuration of its thread.
#include <immintrin.h>
#include <sys/mman.h>

#include <algorithm>
#include <cstring>
#include <mutex>

#include "base/cpu.h"
#include "base/status.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

WorkerCtx g_contexts[kMaxSlots];
uint32_t g_num_contexts = 0;

constexpr size_t kPage = 4096, kHugePage = 2u << 20;
constexpr size_t round_up(size_t n, size_t to) { return (n + to - 1) / to * to; }

// The three areas of a slot start at different offsets within a page, so that they do not alias each other modulo 4 KB.
struct Area { char* WorkerCtx::*base; size_t WorkerCtx::*cap; size_t colour, initial; };
constexpr Area kAreas[] = {
    {&WorkerCtx::shared, &WorkerCtx::shared_cap, 0, 64u << 10},
    {&WorkerCtx::frame, &WorkerCtx::frame_cap, 1536, 1u << 20},
    {&WorkerCtx::scratch, &WorkerCtx::scratch_cap, 3072, (1u << 20) + 8192},
};

// Layout: unmapped page | colour | capacity | unmapped page. An overrun faults instead of reaching the next area.
size_t mapped_bytes(const Area& a, size_t capacity) { return round_up(a.colour + capacity, kPage); }

char* map_area(const Area& a, size_t capacity) {
  const size_t bytes = mapped_bytes(a, capacity);
  const bool huge = capacity >= kHugePage;
  const size_t slack = huge ? kHugePage : 0;
  auto* p = static_cast<char*>(mmap(nullptr, bytes + slack + 2 * kPage, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
  if (p == MAP_FAILED) return nullptr;
  char* begin = p + kPage;
  if (huge) begin = reinterpret_cast<char*>(round_up(uintptr_t(begin), kHugePage));
  char* const end = p + bytes + slack + 2 * kPage;
  munmap(p, size_t(begin - kPage - p));
  if (end > begin + bytes + kPage) munmap(begin + bytes + kPage, size_t(end - (begin + bytes + kPage)));
  if (mprotect(begin, bytes, PROT_READ | PROT_WRITE) != 0) {
    munmap(begin - kPage, bytes + 2 * kPage);
    return nullptr;
  }
  if (huge) madvise(begin, bytes, MADV_HUGEPAGE);
  return begin + a.colour;
}
void unmap_area(const Area& a, char* base, size_t capacity) {
  if (base) munmap(base - a.colour - kPage, mapped_bytes(a, capacity) + 2 * kPage);
}

bool grow(WorkerCtx& c, const Area& a, size_t want) {
  if (want <= c.*a.cap) return true;
  want = mapped_bytes(a, std::max(want, a.initial)) - a.colour;  // use the last page to its end
  char* p = map_area(a, want);
  if (!p) return false;
  unmap_area(a, c.*a.base, c.*a.cap);
  c.*a.base = p;
  c.*a.cap = want;
  return true;
}

}  // namespace

void allocate_worker_contexts(uint32_t n) {
  for (uint32_t s = 0; s < n; s++) {
    g_contexts[s].slot = s;
    for (const Area& a : kAreas) GW_CHECK_INTERNAL(grow(g_contexts[s], a, a.initial));
  }
  g_num_contexts = n;
}

WorkerCtx& worker_ctx(uint32_t slot) {
  if (!g_num_contexts) [[unlikely]] num_slots();  // starts the pool, which allocates the contexts
  return g_contexts[slot];
}

gwResult reserve_worker_memory(size_t shared, size_t frame, size_t scratch) {
  const size_t want[] = {shared, frame, scratch};
  const WorkerCtx& first = worker_ctx(0);  // all slots have the same sizes, unless an allocation failed half-way
  if (shared <= first.shared_cap && frame <= first.frame_cap && scratch <= first.scratch_cap) return GW_OK;
  GW_CHECK_INTERNAL(!in_region());
  const Lead lead;
  for (uint32_t s = g_num_contexts; s-- > 0;) {  // slot 0 last: its sizes vouch for all
    for (int i = 0; i < 3; i++) {
      if (grow(g_contexts[s], kAreas[i], want[i])) continue;
      set_error_detail("no memory for shared, private or scratch memory of the workers");
      return GW_ERROR_OUT_OF_MEMORY;
    }
  }
  return GW_OK;
}

// ---- AMX ------------------------------------------------------------------------------------------------------------------

namespace {
constexpr uint32_t kMaxPalettes = 64;
struct {
  std::mutex mu;
  alignas(64) char config[kMaxPalettes][64];
  std::atomic<uint32_t> count{0};
} g_palettes;

__attribute__((target("amx-tile"))) void load_tiles(const void* config) { _tile_loadconfig(config); }
__attribute__((target("amx-tile"))) void drop_tiles() { _tile_release(); }
}  // namespace

uint32_t amx_register_config(const void* config64) {
  std::lock_guard lock(g_palettes.mu);
  const uint32_t n = g_palettes.count.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < n; i++) if (!std::memcmp(g_palettes.config[i], config64, 64)) return i + 1;
  GW_CHECK_INTERNAL(n < kMaxPalettes);
  std::memcpy(g_palettes.config[n], config64, 64);
  g_palettes.count.store(n + 1, std::memory_order_release);
  return n + 1;
}
void amx_use_config(uint32_t id) {
  if (t_thread.tile_config == id) return;
  load_tiles(g_palettes.config[id - 1]);
  t_thread.tile_config = id;
}
void release_tiles() {
  if (!t_thread.tile_config) return;
  drop_tiles();
  t_thread.tile_config = 0;
}
void warm_up_tiles() {
  alignas(64) uint8_t config[64] = {1};  // palette 1
  config[16] = 64;                       // tile 0: 64 bytes per row
  config[48] = 1;                        //         1 row
  load_tiles(config);
  drop_tiles();
}

}  // namespace gw::rt
