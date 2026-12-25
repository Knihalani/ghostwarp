// Functional stub: one slot, everything inline, no fault containment. Lets dense, prim, llm and the back ends run their tests before the real pool exists.
// Lead, MXCSR handling and tile configurations behave as documented. Prototype: scratchpad runtime/gw_pool.h.
#include "runtime/pool.h"

#include "base/status.h"

#include <immintrin.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace gw::rt {
namespace {

thread_local int t_depth = 0;
std::recursive_mutex& lead_mutex() { static auto* m = new std::recursive_mutex; return *m; }

char* grow(char* old, size_t* cap, size_t want) {
  if (want <= *cap) return old;
  std::free(old);
  want = (want + 4095) & ~size_t(4095);
  *cap = want;
  return static_cast<char*>(std::aligned_alloc(4096, want));
}
std::vector<char>& palettes() { static std::vector<char> v; return v; }

// Runs body() as a region of the calling thread: MXCSR set, exception flags collected.
template <class F> void as_region(const RegionOptions& opt, F body) {
  constexpr uint32_t kFlags = 0x3f;
  const uint32_t saved = _mm_getcsr();
  _mm_setcsr(opt.mxcsr & ~kFlags);
  t_depth++;
  body();
  t_depth--;
  if (opt.fp_flags) *opt.fp_flags = _mm_getcsr() & kFlags;
  _mm_setcsr(saved);
}

struct SoloTeam final : Team {
  uint32_t next = 0;
  uint64_t done = 0;
  void wait(uint32_t) override { next = 0; }
  bool steal(uint32_t* i, uint32_t limit) override { return next < limit ? (*i = next++, true) : false; }
  void post(uint32_t, uint64_t step) override { done = std::max(done, step); }
  void await(uint32_t, uint64_t step) override { GW_CHECK_INTERNAL(done >= step); }
};

}  // namespace

uint32_t num_slots() { return 1; }
uint32_t current_slot() { return 0; }
bool in_region() { return t_depth > 0; }

Lead::Lead() : slot_(0) {
  GW_CHECK_INTERNAL(!in_region());
  lead_mutex().lock();
}
Lead::~Lead() { lead_mutex().unlock(); }

WorkerCtx& worker_ctx(uint32_t) {
  static WorkerCtx ctx = [] {
    WorkerCtx c;
    c.scratch = grow(nullptr, &c.scratch_cap, (1u << 20) + 8192);
    c.shared = grow(nullptr, &c.shared_cap, 65536);
    c.frame = grow(nullptr, &c.frame_cap, 1u << 20);
    return c;
  }();
  return ctx;
}
gwResult reserve_worker_memory(size_t shared, size_t frame, size_t scratch) {
  Lead lead;
  WorkerCtx& c = worker_ctx(0);
  c.shared = grow(c.shared, &c.shared_cap, shared);
  c.frame = grow(c.frame, &c.frame_cap, frame);
  c.scratch = grow(c.scratch, &c.scratch_cap, scratch);
  return c.shared && c.frame && c.scratch ? GW_OK : GW_ERROR_OUT_OF_MEMORY;
}

Fault run_inline(uint32_t nchunks, RegionFn fn, void* ctx, const RegionOptions& opt) {
  if (in_region()) {
    as_region(opt, [&] { fn(ctx, 0, nchunks, 0); });
  } else {
    Lead lead;
    as_region(opt, [&] { fn(ctx, 0, nchunks, 0); });
  }
  return kNoFault;
}
Fault parallel_for(uint32_t nchunks, uint32_t, RegionFn fn, void* ctx, const RegionOptions& opt) {
  if (nchunks) return run_inline(nchunks, fn, ctx, opt);
  if (opt.fp_flags) *opt.fp_flags = 0;
  return kNoFault;
}
Fault run_team(uint32_t ranks, TeamFn fn, void* ctx, const RegionOptions& opt) {
  GW_CHECK_INTERNAL(ranks == 1);
  struct Call { TeamFn fn; void* ctx; } call{fn, ctx};
  return run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t) {
    SoloTeam team;
    static_cast<Call*>(c)->fn(static_cast<Call*>(c)->ctx, 0, 1, team);
  }, &call, opt);
}
void set_background_threads(uint32_t) {}

uint32_t amx_register_config(const void* config64) {
  auto& v = palettes();
  for (size_t i = 0; i < v.size(); i += 64) if (!std::memcmp(&v[i], config64, 64)) return uint32_t(i / 64 + 1);
  v.insert(v.end(), static_cast<const char*>(config64), static_cast<const char*>(config64) + 64);
  return uint32_t(v.size() / 64);
}
__attribute__((target("amx-tile"))) void amx_use_config(uint32_t id) { _tile_loadconfig(&palettes()[(id - 1) * 64]); }

double parallel_threshold_ns() { return 1500; }
PoolCounters pool_counters() { return {}; }

}  // namespace gw::rt
