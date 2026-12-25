#include "runtime/fast_paths.h"

#include <fcntl.h>
#include <linux/membarrier.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <new>

#include "base/cpu.h"
#include "base/env.h"
#include "runtime/arena_internal.h"
#include "runtime/fastpath_internal.h"
#include "runtime/ops.h"
#include "runtime/pool_internal.h"
#include "runtime/stream_handles.h"
#include "runtime/thread_state.h"
#include "runtime/trace.h"

namespace gw::rt {
namespace {

Counter g_grants("immediate.grants"), g_revoked("immediate.revoked"), g_recordings("recorder.starts"), g_recorded("launches.recorded"), g_detached("recorder.detached");

constexpr uint32_t kCacheSize = 256;
constexpr uint32_t kMinRing = 8;     // entries. A shorter ring would make each launch wait for the store of an earlier one
constexpr uint64_t kShortRun = 16;   // launches. Fewer than that, and recording costs more than it saves
constexpr uint32_t kStreak = 1000;   // submissions in a row before one thread gets immediate mode back
constexpr uint64_t kSharedAtLeast_ns = 20'000'000;

bool membarrier_works() { return syscall(SYS_membarrier, MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED, 0, 0) == 0; }
void barrier_on_all_threads() { syscall(SYS_membarrier, MEMBARRIER_CMD_PRIVATE_EXPEDITED, 0, 0); }

// Is the thread blocked in a system call? Then it has finished all instructions before it, and in particular it is not inside a fast path. The file contains the
// number of the system call, or "running", or -1 for a thread that waits for something else, such as a page fault.
bool asleep_in_kernel(pid_t tid) {
  char path[64], text[32];
  std::snprintf(path, sizeof path, "/proc/self/task/%d/syscall", int(tid));
  const int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  const ssize_t n = read(fd, text, sizeof text);
  close(fd);
  return n > 0 && text[0] >= '0' && text[0] <= '9';
}

std::atomic<gwStream>* stream_handles() {
  static auto* handles = new std::atomic<gwStream>[RingLog::kMaxStreams]();
  return handles;
}

uint32_t fast_hash(const gwFastPlan& p) { return gw_fast_hash(p.key, p.grid_xy, p.block_xy); }
const jit::LaunchPlan* launch_plan(const gwFastPlan* p) { return reinterpret_cast<const jit::LaunchPlan*>(p); }

}  // namespace

void (*g_host_thread_ends)(HostThread& t) = nullptr;
void bind_stream_handle(StreamId s, gwStream handle) { stream_handles()[s].store(handle, std::memory_order_release); }

HostThread::~HostThread() { std::free(ring); }

FastPaths::FastPaths(RingLog& log)
    : log_(log),
      // With GW_CHECK=1 and GW_PROFILE=1 every launch has to be seen.
      immediate_allowed_(membarrier_works() && config().check != 1 && !config().profile && config().trace.empty()),
      recording_allowed_(num_slots() > 1 && !config().eager) {}

// ---- threads -------------------------------------------------------------------------------------------------------------------

void FastPaths::remove(HostThread& me) {
  end_grant(me);
  if (owner_ == &me) owner_ = nullptr;
  if (last_submitter_ == &me) last_submitter_ = nullptr;
  std::erase(threads_, &me);
  gw_tls.cache = no_plans();
}

HostThread& FastPaths::self() {
  if (t_thread.host) return *t_thread.host;
  // Created on the first call, removed when the thread ends. Destructors that run even later get an object that is not registered, and that nobody deletes.
  struct Owner {
    std::unique_ptr<HostThread> thread;
    ~Owner() {
      if (engine_lost()) (void)thread.release();
      else g_host_thread_ends(*thread);
      t_thread.host = nullptr;
      t_thread.ended = true;
    }
  };
  auto* t = new HostThread(pid_t(syscall(SYS_gettid)), !t_thread.ended);
  t_thread.host = t;
  if (t_thread.ended) return *t;
  static thread_local Owner owner;
  owner.thread.reset(t);
  std::lock_guard guard(log_);
  threads_.push_back(t);
  return *t;
}

// ---- immediate mode --------------------------------------------------------------------------------------------------------------

bool FastPaths::end_grant(HostThread& me) {
  const int64_t granted = me.granted.load(std::memory_order_relaxed);
  if (!granted) return false;
  const int64_t left = __atomic_exchange_n(&me.tls->imm_left, 0, __ATOMIC_RELAXED);
  if (left != granted) unannounced_.store(true, std::memory_order_release);
  me.granted.store(0, std::memory_order_release);
  if (left > 0) return false;
  me.next_grant = std::min(2 * me.next_grant, HostThread::kLargestGrant);
  return true;
}

void FastPaths::exclude_others(const HostThread& me) {
  if (last_submitter_ != &me) {
    last_submitter_ = &me;
    streak_ = 0;
  }
  streak_++;
  if (!owner_ || owner_ == &me) return;
  g_revoked.add();
  __atomic_store_n(&gw_multi, 1, __ATOMIC_SEQ_CST);
  barrier_on_all_threads();          // the owner sees gw_multi in its next launch, or we see its `busy`
  while (__atomic_load_n(&owner_->tls->busy, __ATOMIC_ACQUIRE)) sched_yield();
  if (owner_->granted.load(std::memory_order_relaxed)) unannounced_.store(true, std::memory_order_release);
  owner_ = nullptr;
  shared_since_ = tsc();
}

// True if the thread is certain not to use an old grant. The order matters: take the grant away, see the thread asleep, then see that the grant is still gone.
bool FastPaths::rests(HostThread& t) {
  if (!t.granted.load(std::memory_order_acquire)) return true;
  __atomic_store_n(&t.tls->imm_left, 0, __ATOMIC_SEQ_CST);
  return asleep_in_kernel(t.tid) && __atomic_load_n(&t.tls->imm_left, __ATOMIC_SEQ_CST) == 0;
}

void FastPaths::grant(HostThread& me) {
  if (!immediate_allowed_ || !me.registered || reports_enabled()) return;
  if (recording() && !take_over(me)) return;
  if (owner_ != &me) {
    if (owner_) return;
    if (__atomic_load_n(&gw_multi, __ATOMIC_RELAXED)) {
      if (last_submitter_ != &me || streak_ < kStreak || tsc_to_ns(tsc() - shared_since_) < kSharedAtLeast_ns) return;
      streak_ = 0;                   // the next attempt, if this one fails, is as far away
      for (HostThread* t : threads_) if (t != &me && !rests(*t)) return;
      __atomic_store_n(&gw_multi, 0, __ATOMIC_SEQ_CST);
    }
    owner_ = &me;
  }
  g_grants.add();
  me.granted.store(me.next_grant, std::memory_order_relaxed);
  me.tls->sync_refill = HostThread::kSyncRefill;
  __atomic_store_n(&me.tls->imm_left, me.next_grant, __ATOMIC_RELAXED);
}

void FastPaths::publish(HostThread& me, jit::LaunchPlan* plan, const void* stub) {
  gwFastPlan& p = plan->fast;
  if (!stub || !me.registered || plan->any_grid() || !__atomic_load_n(&p.entry, __ATOMIC_ACQUIRE)) return;
  if (!p.key) {
    p.key = stub;
    p.id = next_id_++;
  }
  if (p.key != stub) return;         // the kernel belongs to another stub
  if (!me.cache) {
    me.cache = std::make_unique<const gwFastPlan*[]>(kCacheSize);
    std::fill_n(me.cache.get(), kCacheSize, &g_no_plan);
    me.tls->cache = me.cache.get();
  }
  const uint32_t h = fast_hash(p);
  const gwFastPlan *&first = me.cache[h], *&second = me.cache[h ^ 1];
  if (first == &p || second == &p) return;
  second = first;                    // the older one goes
  first = &p;
}

void FastPaths::unpublish(HostThread& me, const jit::LaunchPlan* plan) {
  if (!me.cache || !plan->fast.key) return;
  const uint32_t h = fast_hash(plan->fast);
  for (const uint32_t way : {h, h ^ 1}) if (me.cache[way] == &plan->fast) me.cache[way] = &g_no_plan;
}

bool FastPaths::forget_kernel(const jit::Kernel* k) {
  for (HostThread* t : threads_) {
    if (!t->cache) continue;
    for (uint32_t i = 0; i < kCacheSize; i++) {
      if (t->cache[i] != &g_no_plan && (!k || launch_plan(t->cache[i])->kernel == k)) __atomic_store_n(&t->cache[i], &g_no_plan, __ATOMIC_RELEASE);
    }
  }
  generation_.fetch_add(1, std::memory_order_release);
  HostThread* t = recorder_.load(std::memory_order_relaxed);
  if (!t) return false;
  bool involved = !k;
  for (uint32_t i = 0; i < pattern_.period; i++) involved |= pattern_.step[i].plan->kernel == k;
  if (!involved) return false;
  disarm(*t);                        // so its next launch takes the slow path, which ends the recording
  return true;
}
void FastPaths::forget_stream(StreamId s) {
  if (HostThread* t = recorder_.load(std::memory_order_relaxed); t && pattern_.step[0].stream == s) disarm(*t);
}

// ---- recording -------------------------------------------------------------------------------------------------------------------

uint64_t FastPaths::pending() const {
  const HostThread* t = recorder_.load(std::memory_order_relaxed);
  return t ? __atomic_load_n(&t->tls->count, __ATOMIC_ACQUIRE) - count_at_start_ - harvested_ : 0;
}

bool FastPaths::may_reach_pinned_memory() const { return recording() && moves_pointers_ && arena_host_allocations(); }

void FastPaths::set_lazy(bool on) {
  if (HostThread* t = recorder_.load(std::memory_order_relaxed)) __atomic_store_n(&t->tls->lazy, uint32_t(on), __ATOMIC_RELEASE);
}

void FastPaths::observe(HostThread& me, const SeenLaunch& l) {
  if (!recording_allowed_ || !me.registered) return;
  if (const uint32_t g = generation_.load(std::memory_order_acquire); me.generation != g) {
    me.generation = g;               // plans that history and loops point to may be gone
    me.history.clear();
    for (auto& loop : me.loops) loop.reset();
  }
  const bool fresh = me.history.count() == 0;
  const uint32_t period = me.history.add(l);
  if (me.hold_off) me.hold_off--;
  if (recording() && !take_over(me)) return;

  // The first launch of a loop that we have seen before?
  for (uint32_t i = 0; i < HostThread::kKnownLoops && me.loops[i]; i++) {
    KnownLoop& known = *me.loops[i];
    if (known.disappointments >= 2 || !known.pattern.matches(0, l)) continue;
    if (!fresh && period) break;     // in the middle of something regular that happens to pass here
    std::rotate(me.loops, me.loops + i, me.loops + i + 1);
    return start(me, me.loops[0]->pattern, 1);
  }

  if (!period || me.hold_off) return;
  auto loop = std::make_unique<KnownLoop>();
  me.history.predict(period, &loop->pattern);
  LaunchPattern& p = loop->pattern;
  bool worth_it = false, uniform = true;
  for (uint32_t k = 0; k < period; k++) {
    worth_it |= p.step[k].company;
    uniform &= p.step[k].stream == l.stream && p.step[k].contract == l.contract && !p.step[k].writes_host;
  }
  if (!worth_it || !uniform) return;
  const uint64_t past = me.history.regular(period);
  p.rewind(past);
  std::rotate(me.loops, me.loops + HostThread::kKnownLoops - 1, me.loops + HostThread::kKnownLoops);
  me.loops[0] = std::move(loop);
  start(me, me.loops[0]->pattern, past);
}

void FastPaths::start(HostThread& me, const LaunchPattern& p, uint64_t from) {
  const StreamId stream = p.step[0].stream;
  const gwStream handle = stream_handles()[stream].load(std::memory_order_acquire);
  if (stream && !handle) return;
  // Every entry of the ring stands for every `size`-th launch, so its parameters advance by that many iterations.
  const uint32_t copies = (kMinRing + p.period - 1) / p.period, size = copies * p.period;
  if (!me.ring) {
    me.ring = static_cast<gwExpect*>(std::aligned_alloc(64, sizeof(gwExpect) * 2 * LaunchLoop::kMaxPeriod));
    if (!me.ring) return;
    std::uninitialized_fill_n(me.ring, 2 * LaunchLoop::kMaxPeriod, g_expect_nothing);
  }
  for (uint32_t i = 0; i < size; i++) {
    const uint32_t k = uint32_t((from + i) % p.period);
    const SeenLaunch& step = p.step[k];
    const gwFastPlan& plan = step.plan->fast;
    gwExpect& e = me.ring[i];
    for (uint32_t w = 0; w < GW_FAST_WORDS; w++) {
      e.next[w] = w < step.nwords ? p.word(from + i, w) : 0;
      e.stride[w] = w < step.nwords ? p.stride[k][w] * copies : 0;
    }
    e.grid_xy = plan.grid_xy;
    e.block_xy = plan.block_xy;
    e.grid_z = plan.grid_z;
    e.block_z = plan.block_z;
    e.stream = handle;
    e.nwords = step.nwords;
    e.link = &me.ring[(i + 1) % size];
    __atomic_store_n(&e.key, step.stub, __ATOMIC_RELAXED);
  }
  pattern_ = p;
  first_ = from;
  count_at_start_ = me.tls->count;
  harvested_ = 0;
  interrupted_at_ = 0;
  double ns = 0;
  moves_pointers_ = false;
  for (uint32_t k = 0; k < p.period; k++) {
    ns += p.step[k].est_ns;
    for (const Slot& slot : p.step[k].plan->info->slots) moves_pointers_ |= slot.kind == ParamKind::Pointer && slot.source == Slot::Param && p.stride[k][slot.offset / 8] != 0;
  }
  ns_per_launch_ = ns / p.period;
  me.tls->cur = me.ring;
  recorder_.store(&me, std::memory_order_release);
  __atomic_store_n(&gw_recording, 1, __ATOMIC_RELEASE);
  g_recordings.add();
  Pool::get().wake_sentinel();       // recorded launches do not wake anybody, so somebody has to be awake
}

// Appends `iterations` whole periods as one operation.
void FastPaths::push_loop(uint64_t iterations) {
  const uint64_t begin = first_ + harvested_, launches = iterations * pattern_.period;
  Op op;
  op.kind = OpKind::LaunchLoop;
  op.stream = pattern_.step[0].stream;
  op.contract = pattern_.step[0].contract;
  op.loop = new LaunchLoop;
  op.loop->period = pattern_.period;
  op.loop->iters = iterations;
  op.loop->reps = 1;
  for (uint32_t k = 0; k < pattern_.period; k++) {
    const uint32_t from = uint32_t((begin + k) % pattern_.period);
    const SeenLaunch& step = pattern_.step[from];
    LaunchLoop::Item& item = op.loop->body[k];
    item.plan = step.plan;
    item.nwords = step.nwords;
    for (uint32_t w = 0; w < GW_FAST_WORDS; w++) {
      item.first[w] = w < step.nwords ? pattern_.word(begin + k, w) : 0;
      item.stride[w] = w < step.nwords ? int64_t(pattern_.stride[from][w]) : 0;
    }
  }
  log_.push(op, launches);
  harvested_ += launches;
}

void FastPaths::push_single() {
  const uint64_t i = first_ + harvested_;
  const SeenLaunch& step = pattern_.step[i % pattern_.period];
  auto* params = step.nwords ? reinterpret_cast<uint64_t*>(log_.payload(step.nwords * 8)) : nullptr;
  for (uint32_t w = 0; w < step.nwords; w++) params[w] = pattern_.word(i, w);
  Op op;
  op.kind = OpKind::Launch;
  op.stream = step.stream;
  op.contract = step.contract;
  op.launch = make_launch(step.plan, step.plan->grid, params);
  log_.push(op);
  harvested_++;
}

FastPaths::Harvest FastPaths::harvest(bool whole_periods_only) {
  uint64_t n = pending();
  if (n && whole_periods_only) n -= n % pattern_.period;
  if (!n) return {0, true};
  const uint64_t before = harvested_;
  bool room = true;
  if (const uint64_t iterations = n / pattern_.period; iterations >= 2) {
    room = log_.has_room(0);
    if (room) push_loop(iterations);
    n -= iterations * pattern_.period;
  }
  for (; room && n; n--) {           // a few launches at the end, or a run that is too short for a loop
    room = log_.has_room(sizeof(uint64_t) * GW_FAST_WORDS);
    if (room) push_single();
  }
  const uint64_t moved = harvested_ - before;
  g_recorded.add(moved);
  return {moved, room};
}

void FastPaths::interrupt(HostThread& me, bool stop) {
  const uint64_t recorded = me.tls->count - count_at_start_, run = recorded - interrupted_at_;
  interrupted_at_ = recorded;
  const bool nothing_new = run == 0 && recorded > 0;  // two calls in a row: says nothing about the loop
  const bool short_run = !nothing_new && run < std::max<uint64_t>(kShortRun, pattern_.period);
  KnownLoop& known = *me.loops[0];   // the one that is being recorded
  if (short_run) {
    known.disappointments++;
    me.failures = std::min(me.failures + 1, 10u);
    me.hold_off = 32u << me.failures;
  } else if (!nothing_new) {
    known.disappointments = 0;
    me.failures = 0;
  }
  if (!stop && !short_run) return;
  me.tls->cur = &g_expect_nothing;
  me.history.clear();
  set_lazy(false);
  recorder_.store(nullptr, std::memory_order_release);
  __atomic_store_n(&gw_recording, 0, __ATOMIC_RELEASE);
}

// The entries stay where they are: tls->cur points to them until the thread starts to record again.
void FastPaths::disarm(HostThread& t) {
  for (uint32_t i = 0; i < 2 * LaunchLoop::kMaxPeriod; i++) __atomic_store_n(&t.ring[i].key, g_expect_nothing.key, __ATOMIC_SEQ_CST);
}

// Another thread is recording. Is it worth trying to end that, because we are the only one who has submitted anything for a while?
bool FastPaths::take_over(const HostThread& me) {
  if (recording(me) || last_submitter_ != &me || streak_ % kStreak != 0 || pending()) return false;
  return detach_sleeper();
}

bool FastPaths::detach_sleeper() {
  HostThread* t = recorder_.load(std::memory_order_relaxed);
  if (!t) return true;
  if (!asleep_in_kernel(t->tid)) return false;  // a first look, which costs the thread nothing
  // Make sure that it records nothing more, and only then that it is not in the middle of recording something.
  disarm(*t);
  if (!asleep_in_kernel(t->tid) || !harvest(false).complete) return false;
  set_lazy(false);
  recorder_.store(nullptr, std::memory_order_release);
  __atomic_store_n(&gw_recording, 0, __ATOMIC_RELEASE);
  g_detached.add();
  return true;
}

}  // namespace gw::rt
