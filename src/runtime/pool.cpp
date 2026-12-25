// The thread pool: regions, workers, idling. The protocol is explained in pool_internal.h.
#include "runtime/pool.h"

#include <immintrin.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>

#include <algorithm>
#include <mutex>
#include <new>

#include "base/cpu.h"
#include "base/env.h"
#include "base/status.h"
#include "runtime/fastpath_internal.h"
#include "runtime/futex.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

constexpr uint32_t kFpFlags = 0x3f;  // sticky exception flags of MXCSR

constexpr uint64_t make_range(uint32_t gen, uint32_t begin, uint32_t end) { return uint64_t(gen) << 32 | begin << 16 | end; }
constexpr uint32_t gen_of(uint64_t word) { return uint32_t(word >> 32); }
constexpr uint32_t begin_of(uint64_t range) { return uint32_t(range >> 16) & 0xffff; }
constexpr uint32_t end_of(uint64_t range) { return uint32_t(range) & 0xffff; }
// For counters with one writer.
void add(std::atomic<uint64_t>& counter) { counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); }

constexpr uint64_t make_done(uint32_t gen, uint32_t flags, uint32_t count) { return uint64_t(gen) << 32 | flags << 16 | count; }

// The random schedule runs chunk (a * i + b) mod n instead of i. a is a prime above any chunk count, so this is a permutation.
constexpr uint64_t kPermutationPrime = 65537;

// What a region changes on the leading thread and has to restore.
class LeaderEnvironment {
 public:
  LeaderEnvironment() : mxcsr_(_mm_getcsr()) {}
  ~LeaderEnvironment() {
    _mm_setcsr(mxcsr_);
    if (!is_pool_thread()) release_tiles();  // the host program may use tiles of its own
  }

 private:
  uint32_t mxcsr_;
  const FastPathPause pause_;        // region functions must not launch
};

}  // namespace

// ---- regions --------------------------------------------------------------------------------------------------------------

Fault Pool::run(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt, bool team) {
  const uint32_t leader = t_thread.slot;
  // Slot 0 takes part if it leads, if a host thread sits there and helps, or if a team needs every slot (then run_team has sent for somebody).
  const bool with_slot_0 = leader == 0 || helper_seat_.load(std::memory_order_relaxed) || (team && nchunks == slots_);
  const uint32_t first = with_slot_0 ? 0 : 1;
  const uint32_t present = slots_ - first;
  const uint32_t busy_elsewhere = background_.load(std::memory_order_relaxed);
  // In a team every part needs a thread of its own, even if that thread has to share a CPU.
  const uint32_t parts = team ? nchunks : std::min(nchunks, busy_elsewhere < present ? present - busy_elsewhere : 1);

  if (++gen_ == 0) ++gen_;  // 0 is what unused mailboxes hold
  const uint32_t gen = gen_;
  add(regions_);
  const Job job{fn, ctx, std::max(grain, 1u), opt.mxcsr & ~kFpFlags, nchunks, !team && (nchunks > parts || busy_elsewhere)};
  // Slot s always gets part s - first, for cache affinity between regions. Only if there are fewer parts than slots the leader may have to take the last one.
  const uint32_t leader_part = std::min(leader - first, parts - 1);
  auto bound = [&](uint32_t part) { return uint32_t(uint64_t(nchunks) * part / parts); };
  auto post = [&](uint32_t slot, uint32_t begin, uint32_t end) {
    mailbox_[slot].job = job;
    mailbox_[slot].range.store(make_range(gen, begin, end), std::memory_order_release);
  };
  for (uint32_t part = 0; part < parts; part++) {
    if (part != leader_part) post(part + first, bound(part), bound(part + 1));
  }
  if (job.may_steal) {  // the others are told that there is something to steal
    for (uint32_t s = parts + first; s < slots_; s++) if (s != leader) post(s, 0, 0);
  }
  post(leader, bound(leader_part), bound(leader_part + 1));

  // Pairs with sleep(): either the sleeper sees its mail, or we see the sleeper.
  std::atomic_thread_fence(std::memory_order_seq_cst);
  const bool asleep = sleepers_.load(std::memory_order_relaxed) != 0;
  if (asleep) {
    wake_word_.fetch_add(1, std::memory_order_seq_cst);
    futex_wake(&wake_word_);
  }

  Claim c;
  if (claim_own(leader, gen, job.grain, &c)) work(leader, job, c);
  private_[leader].seen = gen;

  // Workers that have not started keep their chunks for a moment: taking them away costs more than a normal start. It pays if they sleep or have lost their CPU.
  uint64_t since = tsc(), patience = asleep ? 0 : steal_delay_;
  uint32_t flags = 0;
  for (uint32_t i = 1; !complete(gen, nchunks, &flags); i++) {
    _mm_pause();
    if (tsc() - since < patience) continue;
    while (steal_one(leader, gen)) {}
    since = tsc();
    patience = steal_delay_;
    if (i > 64) sched_yield();  // what is left runs on a thread that may need our CPU
  }
  if (opt.fp_flags) *opt.fp_flags = flags;
  const Fault f = failure_.load(std::memory_order_acquire);
  if (f) {
    failure_.store(0, std::memory_order_relaxed);
    count_fault();
  }
  return f;
}

bool Pool::complete(uint32_t gen, uint32_t nchunks, uint32_t* flags) const {
  uint32_t count = 0, all_flags = 0;
  for (uint32_t s = 0; s < slots_; s++) {
    const uint64_t d = mailbox_[s].done.load(std::memory_order_acquire);
    if (gen_of(d) != gen) continue;
    count += uint32_t(d) & 0xffff;
    all_flags |= uint32_t(d) >> 16;
  }
  *flags = all_flags;
  return count == nchunks;
}

// Takes up to `grain` chunks from the front of the slot's own range.
bool Pool::claim_own(uint32_t slot, uint32_t gen, uint32_t grain, Claim* c) {
  std::atomic<uint64_t>& range = mailbox_[slot].range;
  uint64_t v = range.load(std::memory_order_acquire);
  while (gen_of(v) == gen && begin_of(v) < end_of(v)) {
    const uint32_t begin = begin_of(v), next = std::min(begin + grain, end_of(v));
    if (range.compare_exchange_weak(v, make_range(gen, next, end_of(v)), std::memory_order_acq_rel, std::memory_order_acquire)) {
      *c = {gen, begin, next};
      return true;
    }
  }
  return false;
}

// Takes chunks from the end of another slot's range and works on them.
//
// A slot that the leader has invited to region `invitation`, and that has emptied its own range of that region, takes half of what it finds and puts the rest into
// its own range, where others can steal it again. That is safe because the chunk it holds keeps the region alive, so the next post cannot arrive meanwhile. The
// invitation is what the slot has seen earlier; reading it from the mailbox here could find the next region, whose chunks nobody has taken yet.
// A helper without an invitation (0) takes one chunk of any region: its mailbox may be about to receive a post, so nobody but the leader may write to it.
bool Pool::steal_one(uint32_t slot, uint32_t invitation) {
  Mailbox& own = mailbox_[slot];
  const uint32_t start = seed_ ? random(slot, slots_) : slot + 1;
  for (uint32_t k = 0; k < slots_; k++) {
    const uint32_t victim = (start + k) % slots_;
    if (victim == slot) continue;
    std::atomic<uint64_t>& range = mailbox_[victim].range;
    uint64_t v = range.load(std::memory_order_acquire);
    while (begin_of(v) < end_of(v)) {
      const uint32_t gen = gen_of(v), begin = begin_of(v), end = end_of(v);
      const bool invited = gen == invitation;
      if (!invited && invitation) break;
      uint32_t middle = end - 1;
      if (invited) middle = seed_ ? begin + random(slot, end - begin) : begin + (end - begin) / 2;
      if (!range.compare_exchange_weak(v, make_range(gen, begin, middle), std::memory_order_acq_rel, std::memory_order_acquire)) continue;
      const Job& job = mailbox_[victim].job;  // stays valid: the chunk we hold keeps the region alive
      const uint32_t mine = std::min(middle + job.grain, end);
      if (mine < end) own.range.store(make_range(gen, mine, end), std::memory_order_release);
      add(private_[slot].steals);
      work(slot, job, {gen, middle, mine});
      return true;
    }
  }
  return false;
}

// For a host thread at slot 0 while a pool thread leads: does a piece of the region that is running, if there is one.
bool Pool::help() {
  const uint64_t mail = mailbox_[0].range.load(std::memory_order_acquire);
  Claim c;
  if (claim_own(0, gen_of(mail), 1, &c)) {
    work(0, mailbox_[0].job, c);
    return true;
  }
  return steal_one(0, 0);
}

// Runs the claimed chunks, then all that are left in the slot's own range. Reports them as finished at the end, once.
void Pool::work(uint32_t slot, const Job& job_in_mailbox, Claim c) {
  const Job job = job_in_mailbox;    // constant from here on, so it survives the longjmp
  ThreadState& t = t_thread;
  Private& me = private_[slot];
  if (me.gen != c.gen) {
    me.gen = c.gen;
    me.finished = me.flags = 0;
  }
  me.begin = c.begin;
  me.end = c.end;
  t.region_depth = 1;
  _mm_setcsr(job.mxcsr);

  Landing landing;
  if (_setjmp(landing.where) != 0) {
    // A chunk was abandoned. It counts as finished, and the region has failed. The signal handler ran with fresh control registers and tiles.
    Fault none = 0;
    failure_.compare_exchange_strong(none, t.caught, std::memory_order_acq_rel);
    t.region_depth = 1;
    t.tile_config = 0;
    _mm_setcsr(job.mxcsr);
    me.finished += me.end - me.begin;
    Claim next;
    if (!claim_own(slot, me.gen, job.grain, &next)) goto out;
    me.begin = next.begin;
    me.end = next.end;
  }
  for (;;) {
    if (failure_.load(std::memory_order_relaxed) == 0) [[likely]] {
      t.landing = &landing;
      std::atomic_signal_fence(std::memory_order_seq_cst);
      run_chunks(job, me.gen, me.begin, me.end, slot);
      std::atomic_signal_fence(std::memory_order_seq_cst);
      t.landing = nullptr;
    }
    me.finished += me.end - me.begin;
    Claim next;
    if (!claim_own(slot, me.gen, job.grain, &next)) break;
    me.begin = next.begin;
    me.end = next.end;
  }
out:
  t.region_depth = 0;
  me.flags |= _mm_getcsr() & kFpFlags;
  publish_done(slot);
}

void Pool::run_chunks(const Job& job, uint32_t gen, uint32_t begin, uint32_t end, uint32_t slot) {
  if (!seed_) return job.fn(job.ctx, begin, end, slot);
  const uint64_t shift = mix64(seed_ + gen);
  for (; begin < end; begin++) {
    const auto chunk = uint32_t((begin * kPermutationPrime + shift % job.nchunks) % job.nchunks);
    job.fn(job.ctx, chunk, chunk + 1, slot);
  }
}

void Pool::publish_done(uint32_t slot) {
  const Private& me = private_[slot];
  mailbox_[slot].done.store(make_done(me.gen, me.flags, me.finished), std::memory_order_release);
}

uint32_t Pool::random(uint32_t slot, uint32_t below) {
  Private& me = private_[slot];
  me.random = hash_combine(me.random + seed_, slot);
  return uint32_t(me.random % below);
}

// ---- workers --------------------------------------------------------------------------------------------------------------

void Pool::worker(uint32_t slot) {
  for (;;) {
    const uint32_t gen = await_post(slot);
    Mailbox& box = mailbox_[slot];
    Claim c;
    bool may_steal = true;
    // One chunk first: the job may be read only while we hold one.
    if (claim_own(slot, gen, 1, &c)) {
      may_steal = box.job.may_steal;
      work(slot, box.job, c);
    }
    private_[slot].seen = gen;       // even if there was nothing left
    if (!may_steal) continue;
    // Give the others time to start, or their ranges would travel for nothing. The delay must exceed a fork and join: 0.4 us slowed down the next region.
    bool superseded = false;
    for (const uint64_t t0 = tsc(); tsc() - t0 < steal_delay_ && !superseded; _mm_pause()) {
      superseded = gen_of(box.range.load(std::memory_order_relaxed)) != gen;
    }
    if (!superseded) while (steal_one(slot, gen)) {}
  }
}

// Waits for a region that this slot has not seen. Spins with pause, then with sched_yield in between, then sleeps.
uint32_t Pool::await_post(uint32_t slot) {
  const Mailbox& box = mailbox_[slot];
  const Private& me = private_[slot];
  const bool sentinel = slot == 1;
  uint64_t since = tsc();
  for (uint32_t i = 1;; i++) {
    const uint32_t gen = gen_of(box.range.load(std::memory_order_acquire));
    if (gen != me.seen) return gen;
    _mm_pause();
    if (i % 16) continue;
    if (sentinel && i % 64 == 0) {
      const IdleHook hook = idle_hook_.load(std::memory_order_acquire);
      if (hook && hook(false) == Idle::Busy) since = tsc();
    }
    const uint64_t idle = tsc() - since;
    const bool give_way = slot >= slots_ - std::min(background_.load(std::memory_order_relaxed), slots_ - 1);
    if (idle > sleep_after_) {
      if (sleep(slot)) since = tsc();
    } else if (give_way || (idle > yield_after_ && i % 256 == 0)) {
      sched_yield();
    }
  }
}

bool Pool::sleep(uint32_t slot) {
  constexpr uint64_t kNap_ns = 500'000;
  const bool sentinel = slot == 1;
  release_tiles();                   // the kernel need not save them
  if (sentinel) sentinel_sleeps_.store(1, std::memory_order_seq_cst);
  sleepers_.fetch_add(1, std::memory_order_seq_cst);
  const uint32_t word = wake_word_.load(std::memory_order_seq_cst);
  std::atomic_thread_fence(std::memory_order_seq_cst);
  const bool mail = gen_of(mailbox_[slot].range.load(std::memory_order_seq_cst)) != private_[slot].seen;
  const IdleHook hook = sentinel ? idle_hook_.load(std::memory_order_acquire) : nullptr;
  const Idle idle = mail ? Idle::Busy : hook ? hook(true) : Idle::Nothing;
  if (idle != Idle::Busy) {
    add(private_[slot].sleeps);
    futex_wait(&wake_word_, word, idle == Idle::Watch ? kNap_ns : 0);
  }
  sleepers_.fetch_sub(1, std::memory_order_seq_cst);
  if (sentinel) sentinel_sleeps_.store(0, std::memory_order_relaxed);
  return idle != Idle::Watch;
}

void Pool::wake_sentinel() {
  std::atomic_thread_fence(std::memory_order_seq_cst);
  if (!sentinel_sleeps_.load(std::memory_order_relaxed)) return;
  wake_word_.fetch_add(1, std::memory_order_seq_cst);
  futex_wake(&wake_word_);
}

void* Pool::worker_entry(void* arg) {
  const auto slot = uint32_t(uintptr_t(arg));
  t_thread.slot = t_thread.tag = slot;
  prepare_thread_for_faults();
  if (isa() == Isa::Amx) warm_up_tiles();
  Pool& pool = instance();
  pool.present_.fetch_add(1, std::memory_order_release);
  while (!pool.gate_open_.load(std::memory_order_acquire)) sched_yield();
  pool.worker(slot);
  return nullptr;
}

// ---- start ----------------------------------------------------------------------------------------------------------------

namespace {
std::atomic<bool> g_started{false}, g_lost{false};
}
bool engine_lost() { return g_lost.load(std::memory_order_relaxed); }
void watch_for_fork() {
  static std::once_flag once;
  std::call_once(once, [] {
    pthread_atfork(nullptr, nullptr, [] {
      g_lost.store(true, std::memory_order_relaxed);
      // The child has no engine, so its launches must reach the slow path, which says so.
      gw_tls.imm_left = gw_tls.sync_refill = 0;
      gw_tls.lazy = 0;
      gw_tls.cur = &g_expect_nothing;
    });
  });
}

Pool& Pool::instance() {
  // Never destroyed: threads may be running when static objects are.
  static Pool* pool = [] {
    void* memory = aligned_alloc(alignof(Pool), sizeof(Pool));
    GW_CHECK_INTERNAL(memory);
    return new (memory) Pool;
  }();
  return *pool;
}
Pool& Pool::get() {
  Pool& pool = instance();
  if (!g_started.load(std::memory_order_acquire)) [[unlikely]] {
    static std::once_flag once;
    std::call_once(once, [&] { pool.start(); });
  }
  return pool;
}

Pool::Pool() {
  const Config& c = config();
  slots_ = std::clamp(c.threads ? c.threads : cpu().slots, 1u, kMaxSlots);
  seed_ = c.sched_seed;
  const double per_us = cpu().tsc_ghz * 1000;
  steal_delay_ = uint64_t(1.5 * per_us);
  yield_after_ = uint64_t(c.spin_us * per_us);
  // Under a CPU quota spinning uses up time that the program would need later.
  sleep_after_ = uint64_t(c.spin_us * (cpu().quota > 0 ? 3 : 50) * per_us);
}

void Pool::start() {
  install_fault_handlers();
  allocate_worker_contexts(slots_);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 8u << 20);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  cpu_set_t usable;
  CPU_ZERO(&usable);
  const bool pin = config().pin && sched_getaffinity(0, sizeof usable, &usable) == 0;
  for (uint32_t s = 1, cpu_id = 0; s < slots_; s++) {
    pthread_t thread;
    if (pthread_create(&thread, &attr, worker_entry, reinterpret_cast<void*>(uintptr_t(s))) != 0) {
      log(1, "only %u of %u worker threads could be started", s, slots_);
      slots_ = s;
      break;
    }
    if (!pin) continue;
    do cpu_id = (cpu_id + 1) % CPU_SETSIZE; while (!CPU_ISSET(cpu_id, &usable));
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(cpu_id, &one);
    pthread_setaffinity_np(thread, sizeof one, &one);
  }
  pthread_attr_destroy(&attr);
  watch_for_fork();
  // Workers wait at the gate, so nothing they read changes behind their backs. Give them a moment to arrive: the measurement below wants company.
  for (const uint64_t t0 = now_ns(); present_.load(std::memory_order_acquire) + 1 < slots_ && now_ns() - t0 < 5'000'000;) sched_yield();
  gate_open_.store(true, std::memory_order_release);
  if (slots_ > 1) threshold_ns_.store(measure_threshold(), std::memory_order_relaxed);
  g_started.store(true, std::memory_order_release);
}

// Work of T ns on one core takes about T/n + R on n, where R is the time of an empty region. Being faster needs T > R * n/(n-1); the rest of the factor
// covers data that has to move between the caches of the cores.
double Pool::measure_threshold() {
  constexpr int kSamples = 101;
  double ns[kSamples];
  if (!t_thread.prepared) prepare_thread_for_faults();
  const LeaderEnvironment environment;
  const uint64_t regions_before = regions_;
  for (int i = -20; i < kSamples; i++) {
    const uint64_t t0 = tsc();
    run(slots_, 1, [](void*, uint32_t, uint32_t, uint32_t) {}, nullptr, {});
    if (i >= 0) ns[i] = tsc_to_ns(tsc() - t0);
  }
  std::nth_element(ns, ns + kSamples / 2, ns + kSamples);
  regions_ = regions_before;
  return std::clamp(ns[kSamples / 2] * 2.5, 600.0, 5000.0);
}

// Threads that have just been created may share a CPU for a while, and then the first measurement comes out several times too long. So measure again after 1K, 8K
// and 64K regions, which adds a few percent to the time of the regions so far, and keep the smallest.
void Pool::refine_threshold() {
  if (slots_ == 1 || is_pool_thread() || background_.load(std::memory_order_relaxed)) return;
  next_measurement_ = next_measurement_ < 65536 ? next_measurement_ * 8 : ~uint64_t(0);
  threshold_ns_.store(std::min(threshold_ns(), measure_threshold()), std::memory_order_relaxed);
}

PoolCounters Pool::counters() const {
  PoolCounters c{regions_, inline_runs_, 0, 0, faults_};
  for (uint32_t s = 0; s < slots_; s++) {
    c.steals += private_[s].steals.load(std::memory_order_relaxed);
    c.sleeps += private_[s].sleeps.load(std::memory_order_relaxed);
  }
  return c;
}

// ---- the public interface -------------------------------------------------------------------------------------------------

uint32_t num_slots() { return Pool::get().slots(); }
uint32_t current_slot() { return t_thread.slot; }
bool in_region() { return t_thread.region_depth > 0; }
void set_background_threads(uint32_t n) { Pool::get().set_background(n); }
double parallel_threshold_ns() { return Pool::get().threshold_ns(); }
PoolCounters pool_counters() { return Pool::get().counters(); }

namespace {

// A region inside a region: runs on the calling thread and shares the landing site of the outer one, so a fault ends both.
Fault run_nested(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt) {
  const uint32_t outer = _mm_getcsr(), slot = t_thread.slot;
  _mm_setcsr(opt.mxcsr & ~kFpFlags);
  t_thread.region_depth++;
  for (uint32_t b = 0; b < nchunks; b += grain) fn(ctx, b, std::min(nchunks, b + grain), slot);
  t_thread.region_depth--;
  if (opt.fp_flags) *opt.fp_flags = _mm_getcsr() & kFpFlags;
  _mm_setcsr(outer);
  return kNoFault;
}

// On the leading thread alone, outside any region.
Fault run_alone(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt) {
  ThreadState& t = t_thread;
  const uint32_t slot = t.slot;
  Landing landing;
  if (_setjmp(landing.where) != 0) {
    t.region_depth = 0;
    t.tile_config = 0;
    if (opt.fp_flags) *opt.fp_flags = 0;
    Pool::get().count_fault();
    return t.caught;
  }
  _mm_setcsr(opt.mxcsr & ~kFpFlags);
  t.region_depth = 1;
  t.landing = &landing;
  std::atomic_signal_fence(std::memory_order_seq_cst);
  for (uint32_t b = 0; b < nchunks; b += grain) fn(ctx, b, std::min(nchunks, b + grain), slot);
  std::atomic_signal_fence(std::memory_order_seq_cst);
  t.landing = nullptr;
  t.region_depth = 0;
  if (opt.fp_flags) *opt.fp_flags = _mm_getcsr() & kFpFlags;
  return kNoFault;
}

// Chunks in ascending order for kernels whose chunks wait for lower-numbered ones. Every part of the region underneath is a loop over one shared counter.
struct Ascending {
  RegionFn fn;
  void* ctx;
  uint32_t nchunks, grain;
  alignas(128) std::atomic<uint32_t> next{0};
};
void run_ascending(void* c, uint32_t, uint32_t, uint32_t slot) {
  Ascending& a = *static_cast<Ascending*>(c);
  while (Pool::get().failure() == 0) {
    const uint32_t b = a.next.fetch_add(a.grain, std::memory_order_relaxed);
    if (b >= a.nchunks) return;
    a.fn(a.ctx, b, std::min(a.nchunks, b + a.grain), slot);
  }
}

}  // namespace

Fault parallel_for(uint32_t nchunks, uint32_t grain, RegionFn fn, void* ctx, const RegionOptions& opt) {
  GW_CHECK_INTERNAL(nchunks <= 0xffff);
  if (opt.fp_flags) *opt.fp_flags = 0;
  if (!nchunks) return kNoFault;
  grain = std::max(grain, 1u);
  if (in_region()) return run_nested(nchunks, grain, fn, ctx, opt);
  if (engine_lost()) return fault_trap(GW_ERROR_NOT_INITIALIZED);
  Pool& pool = Pool::get();
  const Lead lead;
  const LeaderEnvironment environment;
  if (opt.ascending) {
    if (pool.slots() == 1) return run_alone(nchunks, grain, fn, ctx, opt);
    Ascending a{fn, ctx, nchunks, grain};
    return pool.run(pool.slots(), 1, run_ascending, &a, opt);
  }
  if (nchunks == 1) return run_alone(1, 1, fn, ctx, opt);
  if (pool.threshold_is_due()) pool.refine_threshold();
  return pool.run(nchunks, grain, fn, ctx, opt);  // also with one slot: the random schedule applies there, too
}

Fault run_inline(uint32_t nchunks, RegionFn fn, void* ctx, const RegionOptions& opt) {
  if (opt.fp_flags) *opt.fp_flags = 0;
  if (!nchunks) return kNoFault;
  if (in_region()) return run_nested(nchunks, nchunks, fn, ctx, opt);
  if (engine_lost()) return fault_trap(GW_ERROR_NOT_INITIALIZED);
  Pool& pool = Pool::get();
  const Lead lead;
  const LeaderEnvironment environment;
  pool.count_inline_run();
  return run_alone(nchunks, nchunks, fn, ctx, opt);
}

}  // namespace gw::rt
