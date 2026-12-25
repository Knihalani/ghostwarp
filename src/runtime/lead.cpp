// The lead: who may open regions and use worker memory between them.
#include <immintrin.h>
#include <sched.h>

#include "base/cpu.h"
#include "base/status.h"
#include "runtime/futex.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

struct {
  alignas(128) std::atomic<uint32_t> owner{0};     // tag of the leading thread, 0 = nobody. Tags below kMaxSlots are pool threads
  // Threads that have waited long. As long as there are any, nobody takes the lead without having waited, so a thread that leads again and again cannot shut
  // the others out.
  alignas(128) std::atomic<uint32_t> impatient{0};
  std::atomic<uint32_t> sleeping{0};
} g_lead;

bool is_pool_tag(uint32_t tag) { return tag != 0 && tag < kMaxSlots; }

bool take_free_lead(uint32_t me) {
  uint32_t nobody = 0;
  return g_lead.owner.load(std::memory_order_relaxed) == 0 && g_lead.owner.compare_exchange_strong(nobody, me, std::memory_order_acquire);
}

// A host thread leads from slot 0. A helper that sits there leaves as soon as it sees that no pool thread leads any more.
void take_seat(uint32_t me) {
  std::atomic<uint32_t>& seat = Pool::get().helper_seat();
  uint32_t nobody = 0;
  while (!seat.compare_exchange_weak(nobody, me, std::memory_order_acquire)) {
    nobody = 0;
    _mm_pause();
  }
}

void entered() {
  ThreadState& t = t_thread;
  t.lead_depth = 1;
  if (!t.prepared) [[unlikely]] prepare_thread_for_faults();
  if (!is_pool_thread()) take_seat(t.tag);
}

// Sits at slot 0 and works on the regions of the pool thread that leads, until that is over or done() holds.
bool help_leader(uint32_t me, bool (*done)(void*), void* arg) {
  Pool& pool = Pool::get();
  uint32_t nobody = 0;
  if (!pool.helper_seat().compare_exchange_strong(nobody, me, std::memory_order_acquire)) return false;
  uint64_t last = tsc();
  for (uint32_t i = 1; is_pool_tag(g_lead.owner.load(std::memory_order_acquire)) && !(done && done(arg)); i++) {
    if (pool.help()) last = tsc();
    else _mm_pause();
    if (i % 64 == 0 && tsc() - last > 200'000) sched_yield();  // about 0.1 ms without work: the leader is busy with something serial
  }
  release_tiles();
  pool.helper_seat().store(0, std::memory_order_release);
  return true;
}

}  // namespace

bool try_lead() {
  ThreadState& t = t_thread;
  if (t.lead_depth) return t.lead_depth++, true;
  if (g_lead.impatient.load(std::memory_order_relaxed) || !take_free_lead(thread_tag())) return false;
  entered();
  return true;
}

bool lead_unless(bool (*done)(void*), void* arg) {
  ThreadState& t = t_thread;
  GW_CHECK_INTERNAL(!in_region());   // see the rules in pool.h: a region that waited for the lead would wait for itself
  if (t.lead_depth) return t.lead_depth++, true;
  const uint32_t me = thread_tag();
  uint64_t since = 0;
  bool impatient = false, taken = false;
  for (uint32_t i = 0;; i++) {
    if (done && done(arg)) break;
    if ((impatient || g_lead.impatient.load(std::memory_order_relaxed) == 0) && take_free_lead(me)) {
      taken = true;
      break;
    }
    if (!is_pool_thread() && is_pool_tag(g_lead.owner.load(std::memory_order_relaxed)) && help_leader(me, done, arg)) continue;
    _mm_pause();
    if (i % 32) continue;
    const uint64_t now = tsc();
    if (!since) since = now;
    const double waited = tsc_to_ns(now - since);
    if (waited > 20'000 && !impatient) {
      impatient = true;
      g_lead.impatient.fetch_add(1, std::memory_order_relaxed);
    }
    if (waited > 1'000'000) {
      // The timeout covers a release that does not see us, and conditions that nobody signals.
      g_lead.sleeping.fetch_add(1, std::memory_order_seq_cst);
      if (const uint32_t owner = g_lead.owner.load(std::memory_order_seq_cst)) futex_wait(&g_lead.owner, owner, 500'000);
      g_lead.sleeping.fetch_sub(1, std::memory_order_relaxed);
    } else if (waited > 20'000) {
      sched_yield();
    }
  }
  if (impatient) g_lead.impatient.fetch_sub(1, std::memory_order_relaxed);
  if (taken) entered();
  return taken;
}

void release_lead() {
  ThreadState& t = t_thread;
  if (--t.lead_depth) return;
  if (!is_pool_thread()) {
    release_tiles();
    Pool::get().helper_seat().store(0, std::memory_order_release);
  }
  g_lead.owner.store(0, std::memory_order_release);
  if (g_lead.sleeping.load(std::memory_order_relaxed)) futex_wake(&g_lead.owner, 1);
}

uint32_t suspend_lead() {
  const uint32_t depth = t_thread.lead_depth;
  GW_CHECK_INTERNAL(depth > 0);
  t_thread.lead_depth = 1;
  release_lead();
  return depth;
}
void resume_lead(uint32_t depth) {
  lead_unless(nullptr, nullptr);
  t_thread.lead_depth = depth;
}

Lead::Lead() : slot_(t_thread.slot) { lead_unless(nullptr, nullptr); }
Lead::~Lead() { release_lead(); }

}  // namespace gw::rt
