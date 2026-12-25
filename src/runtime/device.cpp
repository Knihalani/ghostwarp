#include "runtime/device.h"

#include <sched.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "base/cpu.h"
#include "base/env.h"
#include "runtime/arena.h"
#include "runtime/arena_internal.h"
#include "runtime/device_impl.h"
#include "runtime/fastpath_internal.h"
#include "runtime/ledger.h"
#include "runtime/ledger_internal.h"
#include "runtime/ops.h"
#include "runtime/pool_internal.h"
#include "runtime/trace.h"
#include "runtime/trace_internal.h"

namespace gw::rt {
namespace {

Counter g_launches("launches"), g_inline("launches.inline"), g_direct("launches.direct"), g_deferred("launches.deferred"), g_kicks("log.kicks"),
    g_host_fns("host_functions");

gwResult lost() {
  set_error_detail("this process was forked after ghostwarp had started; the child cannot use it");
  return GW_ERROR_NOT_INITIALIZED;
}
gwResult invalid(gwResult code, const char* why) {
  set_error_detail(why);
  return code;
}

// What the arena says about memory that an operation touches.
struct Place {
  bool known = false;                // inside one allocation or registration
  uint32_t flags = 0;
  bool pinned() const { return known && (flags & GW_MEM_HOST); }
};
Place place_of(Range r) {
  AllocInfo a;
  if (!arena_find(r.lo, &a) || !a.range.contains(r)) return {};
  return {true, a.flags};
}

// Do the two sides of a copy share a byte? Exact if the pitches are equal; else only certain overlaps are reported.
bool copy_overlaps(const Op& op) {
  if (!copy_source(op).overlaps(copy_destination(op))) return false;
  if (op.kind == OpKind::Copy) return true;
  if (op.copy.dpitch != op.copy.spitch) return false;
  const auto d = uintptr_t(op.copy.dst), s = uintptr_t(op.copy.src);
  const size_t distance = d > s ? d - s : s - d, rows = distance / op.copy.dpitch, columns = distance % op.copy.dpitch;
  return (columns < op.copy.bytes && rows < op.copy.height) || (op.copy.dpitch - columns < op.copy.bytes && rows + 1 < op.copy.height);
}

// Packed parameters of one launch on the stack of the submitting thread.
class ParamBlock {
 public:
  explicit ParamBlock(size_t bytes) : size_((bytes + 7) / 8 * 8), p_(size_ <= sizeof small_ - 64 ? small_ : static_cast<char*>(std::aligned_alloc(64, (size_ + 127) / 64 * 64))) {
    GW_CHECK_INTERNAL(p_);
    std::memset(p_, 0, size_);       // padding has to be zero, because the recorder compares words
  }
  ~ParamBlock() { if (p_ != small_) std::free(p_); }
  ParamBlock(const ParamBlock&) = delete;
  char* data() { return p_; }

 private:
  size_t size_;
  char* p_;
  alignas(64) char small_[512 + 64];
};

}  // namespace

bool api_permitted() { return !t_thread.region_depth && !t_thread.engine_code; }

// ---- execution ---------------------------------------------------------------------------------------------------------------

Device::Impl::Impl() : may_defer(num_slots() > 1 && !config().eager) {}

HostThread& Device::Impl::enter(Call call) {
  HostThread& me = fast.self();
  if (me.granted.load(std::memory_order_relaxed)) {
    // Nobody counted the immediate launches, nor the syncs between them. But if the grant has been used up, then the last ones came without a sync.
    const bool used_up = fast.end_grant(me);
    window_launches_.store(used_up ? HostThread::kSyncRefill : 0, std::memory_order_relaxed);
  }
  if (fast.recording()) catch_up(me, call);
  if (call == Call::Other) me.history.clear();
  return me;
}

void Device::Impl::catch_up(HostThread& me, Call call) {
  for (bool done = false; !done;) {
    {
      std::lock_guard guard(log);
      done = harvest(false);
      // The recording thread itself comes here with a launch that was not the expected one, or with something else, after which the loop may well go on.
      if (done && fast.recording(me) && (call != Call::Unobserved || log.failed())) fast.interrupt(me, call == Call::Launch || log.failed());
      update_lazy();
    }
    if (!done) make_room();
  }
  Pool::get().wake_sentinel();       // it may have stopped watching the recorder
}

// Locked. Like FastPaths::harvest, with the bookkeeping.
bool Device::Impl::harvest(bool whole_periods_only) {
  const FastPaths::Harvest h = fast.harvest(whole_periods_only);
  g_launches.add(h.launches);
  count_launches(uint32_t(std::min<uint64_t>(h.launches, 1000)));
  queued_ns.fetch_add(double(h.launches) * fast.ns_per_launch(), std::memory_order_relaxed);
  if (h.launches && fast.may_reach_pinned_memory()) pinned_writer.store(log.end(), std::memory_order_release);
  return h.complete;
}

// As in CUDA, a program that fills the queue while a host function waits for the submitting thread hangs.
void Device::Impl::make_room() { wait_until(std::min(log.head() + RingLog::kOps / 2, log.end()), HostFns::No); }

void Device::Impl::announce_immediate_launches() {
  if (!fast.take_unannounced()) return;
  if (Ledger::get().idle()) Ledger::get().note_unknown();
  else ledger_note_everything();
}

void Device::Impl::run_until(uint64_t position, HostFns host_fns) {
  const uint32_t slot = current_slot();
  announce_immediate_launches();
  while (log.head() < position) {
    if (log.host_fn_at_head()) {
      if (log.host_fn_running()) return;
      if (host_fns == HostFns::No) return post_service();
      g_host_fns.add();
      log.run_host_fn();
      continue;
    }
    const uint64_t before = log.head();
    executor->drain(log, std::min(position, log.tail()), slot);
    GW_CHECK_INTERNAL(log.head() > before);
  }
  if (log.empty()) queued_ns.store(0, std::memory_order_relaxed);
  if (log.failed() && fast.recording()) {  // the next sync has to report it
    std::lock_guard guard(log);
    fast.set_lazy(false);
  }
}

void Device::Impl::wait_until(uint64_t position, HostFns host_fns, uint64_t deadline_ns) {
  struct Goal { RingLog& log; uint64_t position, deadline; } goal{log, position, deadline_ns};
  const auto reached = [](void* p) {
    const Goal& g = *static_cast<Goal*>(p);
    return g.log.head() >= g.position || (g.deadline && now_ns() > g.deadline);
  };
  while (!reached(&goal)) {
    if (log.host_fn_at_head() && (log.host_fn_running() || host_fns == HostFns::No)) {
      if (!log.host_fn_running()) post_service();
      const uint32_t depth = t_thread.lead_depth ? suspend_lead() : 0;  // whoever runs the function needs the lead before and after
      log.wait_for_host_fn();
      if (depth) resume_lead(depth);
      continue;
    }
    if (!lead_unless(reached, &goal)) return;
    run_until(position, host_fns);
    release_lead();
  }
}

void Device::Impl::start_soon(uint64_t position) {
  raise_to(urgent_, position);
  if (num_slots() > 1) Pool::get().wake_sentinel();
  else post_service();
}

// The service thread runs the host function at the head of the log and then whatever has become urgent.
void Device::Impl::post_service() {
  if (service_posted_.exchange(true, std::memory_order_acq_rel)) return;
  service_post([](void* p) {
    auto& self = *static_cast<Impl*>(p);
    self.service_posted_.store(false, std::memory_order_release);
    if (self.log.host_fn_at_head() && !self.log.host_fn_running()) self.wait_until(self.log.head() + 1);
    self.wait_until(std::min(self.urgent_.load(std::memory_order_acquire), self.log.end()));
    if (!self.log.empty() && num_slots() > 1) Pool::get().wake_sentinel();  // the rest is not urgent, but it must not be forgotten
  }, this);
}

Pool::Idle Device::Impl::idle_work(bool asleep) {
  using Idle = Pool::Idle;
  uint64_t recorded = 0;
  double recorded_ns = 0;
  if (fast.recording()) {
    std::lock_guard guard(log);
    recorded = fast.pending();
    recorded_ns = double(recorded) * fast.ns_per_launch();
  }
  const uint64_t head = log.head(), tail = log.end();
  if (head == tail && !recorded) {
    seen_.head = ~uint64_t(0);       // time starts when something is submitted
    if (!asleep || !fast.recording()) return Idle::Nothing;
    std::lock_guard guard(log);      // a thread that records does not wake us, so either it stops, or we do not sleep
    if (!fast.detach_sleeper()) return Idle::Watch;
    return log.empty() ? Idle::Nothing : Idle::Busy;
  }
  if (log.host_fn_at_head()) {       // not our business, but somebody has to know about it
    if (!log.host_fn_running()) post_service();
    return Idle::Nothing;
  }
  const uint64_t now = tsc(), submitted = tail + recorded;
  if (head != seen_.head) seen_.head = head, seen_.head_since = now;
  if (submitted != seen_.submitted) seen_.submitted = submitted, seen_.submitted_since = now;
  const double age = tsc_to_ns(now - seen_.head_since), quiet = tsc_to_ns(now - seen_.submitted_since);
  const bool overdue = age > 2'000'000;
  uint64_t until = std::min(urgent_.load(std::memory_order_acquire), tail);
  if (head >= until && !overdue && quiet < 20'000) return Idle::Busy;  // the time will come
  if (!try_lead()) {
    sched_yield();
    return Idle::Busy;
  }
  if (head >= until) {
    const double ns = queued_ns.load(std::memory_order_relaxed) + recorded_ns;
    // What has been recorded gains from more iterations; what is in the log is a question for the executor.
    if (overdue || ns > 50'000 || (!recorded && !executor->wants_more(log))) {
      if (recorded) {
        std::lock_guard guard(log);
        harvest(quiet < 20'000);     // the program is still at it: leave the iteration that it is in the middle of
      }
      until = log.end();
    }
  }
  if (log.head() < until) {
    g_kicks.add();
    run_until(until, HostFns::No);
  }
  release_lead();
  return Idle::Busy;
}

uint64_t Device::Impl::must_have_run() const {
  const uint64_t end = log.end();
  // The program may read managed memory after a sync, and nobody tells us whether an operation writes any.
  if (!config().lazy_sync || arena_managed_allocations()) return end;
  return std::min(end, std::max({pinned_writer.load(std::memory_order_acquire), foreign_writer.load(std::memory_order_acquire), other_effect.load(std::memory_order_acquire)}));
}
bool Device::Impl::lazy_sync_allowed() const {
  return config().lazy_sync && !log.failed() && !arena_managed_allocations() && must_have_run() <= log.head() && !fast.may_reach_pinned_memory();
}
void Device::Impl::update_lazy() {
  if (config().lazy_sync) fast.set_lazy(lazy_sync_allowed());
}

void Device::Impl::end_window() {
  const uint32_t n = window_launches_.exchange(0, std::memory_order_relaxed);
  if (n) launches_per_window_.store(launches_per_window_.load(std::memory_order_relaxed) * 0.75f + float(std::min(n, 1000u)) * 0.25f, std::memory_order_relaxed);
}
gwResult Device::Impl::finish_window() {
  end_window();
  return log.error.report();
}

// ---- submission ----------------------------------------------------------------------------------------------------------------

gwResult Device::Impl::refuse(StreamId s) const {
  if (!log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  // An error that nobody has seen yet: accept the operation, which will be dropped, and let the next synchronising call deliver the news.
  return log.failed() && log.error.reported() ? const_cast<StickyError&>(log.error).report() : GW_OK;
}

gwResult Device::Impl::launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, StreamId s, uint32_t contract, const void* stub) {
  if (const gwResult r = refuse(s)) return r;
  HostThread& me = fast.self();
  g_launches.add();
  count_launches(1);
  Op op;
  op.kind = OpKind::Launch;
  op.stream = s;
  op.contract = contract;
  op.launch = make_launch(plan, grid, params);

  // Pointers into memory that nobody has told us about: see submit_copy.
  bool foreign = false;
  const Range window = arena_window();
  for (const Slot& slot : plan->info->slots) {
    if (slot.kind != ParamKind::Pointer || slot.source != Slot::Param) continue;
    const uint64_t p = load_slot(slot, params, {});
    foreign |= p && !(window.lo <= p && p < window.hi);
  }

  const bool leading = try_lead();
  Admission a;
  if (leading) {
    announce_immediate_launches();
    a = executor->admit(op.launch);
  }
  const bool company = a.wants_company && window_pays();
  if (company) me.company = kCompanyLasts;
  else if (leading && me.company) me.company--;
  if (!stub) me.history.clear();     // only launches through stubs can be recorded
  else if (me.company) observe(me, op, stub, leading ? &a : nullptr, foreign);

  // Start a window, or join the one that is open.
  const bool join = leading && may_defer && !a.writes_host && !log.failed() && (company || !log.empty());
  if (leading && !join && !a.worth_planning && !log.failed() && !reports_enabled() && !tracing()) {
    uint64_t epoch = 0;
    {
      std::lock_guard guard(log);
      fast.exclude_others(me);
      if (log.empty()) epoch = log.begin_unlogged(s);
    }
    if (epoch) {
      const bool is_short = a.trusted && a.est_ns < parallel_threshold_ns();
      (is_short ? g_inline : g_direct).add();
      if (const Fault f = executor->run_now(op.launch, contract, current_slot())) log.error.raise(fault_code(f), describe(op) + ": " + describe_fault(f));
      log.end_unlogged(s, epoch);
      if (stub) offer_fast_path(me, plan, stub, is_short && !company);
      release_lead();
      return GW_OK;                  // errors of the execution are reported by the next synchronising call
    }
  }
  const uint32_t bytes = plan->info->param_bytes;
  const uint64_t position = append(op, {.pinned = !leading || a.writes_host, .foreign = foreign}, bytes, [&](Op& logged, char* storage) {
    if (bytes) std::memcpy(storage, params, (bytes + 7) / 8 * 8);
    logged.launch.launch.params = bytes ? storage : nullptr;
  });
  if (leading) {
    queued_ns.fetch_add(a.est_ns, std::memory_order_relaxed);
    if (!join) run_until(position, HostFns::No);
    release_lead();
  }
  if (join) {
    g_deferred.add();
    if (position == log.head() + 1) Pool::get().wake_sentinel();  // the first of a window. Later ones find the sentinel awake
  } else if (log.head() < position) {
    start_soon(position);
  }
  return GW_OK;
}

// The recorder looks for loops in the launches of this thread. a: null if the executor could not be asked.
void Device::Impl::observe(HostThread& me, const Op& op, const void* stub, const Admission* a, bool foreign) {
  const jit::LaunchPlan& plan = *op.launch.plan;
  const uint32_t nwords = (plan.info->param_bytes + 7) / 8;
  if (foreign || nwords > GW_FAST_WORDS || plan.any_grid() || plan.dynamic_shared) return me.history.clear();
  SeenLaunch l;
  l.plan = op.launch.plan;
  l.stub = stub;
  l.stream = op.stream;
  l.contract = op.contract;
  l.nwords = nwords;
  l.est_ns = a ? float(a->est_ns) : 0;
  l.company = a && a->wants_company;
  l.writes_host = a && a->writes_host;
  std::memset(l.words, 0, sizeof l.words);
  if (nwords) std::memcpy(l.words, op.launch.launch.params, nwords * 8);
  std::lock_guard guard(log);
  fast.observe(me, l);
  update_lazy();
}

// After a launch that ran at once: the next one like it may come without asking.
void Device::Impl::offer_fast_path(HostThread& me, jit::LaunchPlan* plan, const void* stub, bool suitable) {
  std::lock_guard guard(log);
  if (!suitable) return fast.unpublish(me, plan);
  fast.publish(me, plan, stub);
  if (!me.company && log.empty() && !log.failed() && Ledger::get().idle()) fast.grant(me);
}

uint64_t Device::Impl::submit(const Op& op, Visible visible, Start start, const void* payload, size_t payload_bytes) {
  const uint64_t position = append(op, visible, payload_bytes, [&](Op& logged, char* storage) {
    if (!payload_bytes) return;
    std::memcpy(storage, payload, payload_bytes);
    if (logged.kind == OpKind::Native) {  // the context, then the spans
      logged.native.ctx = storage;
      logged.native.spans = reinterpret_cast<const gwSpan*>(storage + payload_bytes - logged.native.nspans * sizeof(gwSpan));
    }
  });
  if (start == Start::BeforeReturn) {
    wait_until(position);
    return position;
  }
  // Is there a window that this operation may join? Then the planner will see it together with the launches around it.
  if (start == Start::Lazy && may_defer && position > log.head() + 1 && !log.failed()) return position;
  if (try_lead()) {
    run_until(position, HostFns::No);
    release_lead();
  }
  if (log.head() < position) start_soon(position);
  return position;
}

// Memory that is neither ours nor registered must not be touched after the call returns. If such a source cannot be read by running the copy right now, its bytes
// are staged in the log. That reads them ahead of the operations that are still pending, so it is not allowed if one of those may write them.
gwResult Device::Impl::submit_copy(Op op, CopyMode mode) {
  const bool flat = op.kind == OpKind::Copy;
  const Place src = place_of(copy_source(op)), dst = place_of(copy_destination(op));
  if (mode == CopyMode::Blocking || !dst.known) {
    submit(op, {}, Start::BeforeReturn);
    return finish_window();
  }
  const Start start = dst.pinned() ? Start::Soon : Start::Lazy;
  const bool read_now = !src.known || mode == CopyMode::HostSource;
  const Visible visible{.pinned = dst.pinned()};
  if (!read_now) {
    submit(op, visible, start);
    return GW_OK;
  }

  if (log.empty() && try_lead()) {   // the usual case: nothing is pending
    const uint64_t position = append(op, visible);
    run_until(position, HostFns::No);
    release_lead();
    wait_until(position);            // returns at once, unless another thread has just submitted a host function
    return GW_OK;
  }
  const size_t bytes = op.copy.bytes * (flat ? 1 : op.copy.height);
  const uint64_t writer = !src.known ? foreign_writer.load(std::memory_order_acquire) : src.pinned() ? pinned_writer.load(std::memory_order_acquire) : log.end();
  if (bytes > RingLog::kLargestPayload || log.head() < writer) {
    submit(op, visible, Start::BeforeReturn);
    return GW_OK;
  }
  const Op original = op;
  const uint64_t position = append(op, visible, bytes, [&](Op& logged, char* storage) {
    for (size_t y = 0; y < (flat ? 1 : original.copy.height); y++) {
      std::memcpy(storage + y * original.copy.bytes, static_cast<const char*>(original.copy.src) + y * original.copy.spitch, original.copy.bytes);
    }
    logged.copy.src = storage;
    logged.copy.spitch = original.copy.bytes;
    logged.staged = true;
  });
  if (start == Start::Soon || !may_defer || position == log.head() + 1) start_soon(position);
  return GW_OK;
}

// ---- the public class ------------------------------------------------------------------------------------------------------------

std::atomic<Device::Impl*> Device::Impl::instance{nullptr};

Device::Device() : p_(new Impl) {
  Impl::instance.store(p_.get(), std::memory_order_release);
  g_host_thread_ends = Impl::thread_ends;
  Pool::get().set_idle_hook([](bool asleep) { return Impl::instance.load(std::memory_order_acquire)->idle_work(asleep); });
  tracing();                         // registers its own exit handler, which has to run after ours
  std::atexit(Impl::at_exit);
}
Device& Device::get() { static Device* d = new Device; return *d; }

// Work that is pending when the program ends may still print something or write a file that it has mapped. But a program that is stuck must be able to end.
void Device::Impl::at_exit() {
  if (engine_lost() || !api_permitted()) return;
  Impl& self = *instance.load(std::memory_order_acquire);
  self.enter();
  self.wait_until(self.log.end(), HostFns::Yes, now_ns() + 2'000'000'000);
}

void Device::Impl::thread_ends(HostThread& me) {
  Impl& self = *instance.load(std::memory_order_acquire);
  if (self.fast.recording(me)) self.catch_up(me, Call::Launch);  // that is how a recording ends for good
  std::lock_guard guard(self.log);
  self.fast.remove(me);
}

void Device::set_executor(std::unique_ptr<Executor> e) {
  p_->enter();
  p_->wait_until(p_->log.end());
  const Lead lead;
  p_->run_until(p_->log.end(), Impl::HostFns::Yes);
  p_->executor = std::move(e);
}

gwResult Device::launch(jit::LaunchPlan* plan, Dim3 grid, const void* params, size_t bytes, StreamId s, uint32_t contract) {
  if (engine_lost()) return lost();
  p_->enter(Impl::Call::Launch);
  const uint32_t need = plan->info->param_bytes;
  if (bytes < need) return invalid(GW_ERROR_INVALID_VALUE, "fewer bytes of arguments than the kernel has parameters");
  ParamBlock block(need);
  // Copied parameter by parameter, so that padding stays zero.
  for (const ParamInfo& p : plan->info->params) std::memcpy(block.data() + p.offset, static_cast<const char*>(params) + p.offset, p.size);
  return p_->launch(plan, grid, block.data(), s, contract, nullptr);
}

gwResult Device::launch_args(jit::LaunchPlan* plan, Dim3 grid, void* const* args, StreamId s, uint32_t contract, const void* stub_key) {
  if (engine_lost()) return lost();
  p_->enter(Impl::Call::Launch);
  ParamBlock block(plan->info->param_bytes);
  const std::vector<ParamInfo>& params = plan->info->params;
  for (size_t i = 0; i < params.size(); i++) std::memcpy(block.data() + params[i].offset, args[i], params[i].size);
  return p_->launch(plan, grid, block.data(), s, contract, stub_key);
}

gwResult Device::native(gwNativeFn fn, const void* ctx, size_t ctx_bytes, const gwSpan* spans, uint32_t n, StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  if (const gwResult r = p_->refuse(s)) return r;
  Op op;
  op.kind = OpKind::Native;
  op.stream = s;
  op.native = {fn, nullptr, nullptr, n};
  const size_t spans_at = (ctx_bytes + 15) / 16 * 16, bytes = spans_at + n * sizeof(gwSpan);
  ParamBlock block(bytes);
  if (ctx_bytes) std::memcpy(block.data(), ctx, ctx_bytes);
  if (n) std::memcpy(block.data() + spans_at, spans, n * sizeof(gwSpan));
  Visible visible;
  for (uint32_t i = 0; i < n; i++) {
    if (!(spans[i].mode & GW_WRITE)) continue;
    const Place p = place_of({uintptr_t(spans[i].p), uintptr_t(spans[i].p) + spans[i].bytes});
    visible.pinned |= p.pinned();
    visible.foreign |= !p.known;
  }
  p_->submit(op, visible, visible.pinned || visible.foreign ? Impl::Start::Soon : Impl::Start::Lazy, block.data(), bytes);
  return GW_OK;
}

gwResult Device::copy(void* dst, const void* src, size_t bytes, StreamId s, CopyMode mode) {
  if (engine_lost()) return lost();
  p_->enter();
  if (const gwResult r = p_->refuse(s)) return r;
  if (!bytes) return GW_OK;
  Op op;
  op.kind = OpKind::Copy;
  op.stream = s;
  op.copy = {dst, src, bytes, bytes, bytes, 1};
  if (copy_overlaps(op)) return invalid(GW_ERROR_INVALID_VALUE, "source and destination overlap");
  return p_->submit_copy(op, mode);
}
gwResult Device::copy2d(void* dst, size_t dpitch, const void* src, size_t spitch, size_t width, size_t height, StreamId s, CopyMode mode) {
  if (engine_lost()) return lost();
  p_->enter();
  if (const gwResult r = p_->refuse(s)) return r;
  if (!width || !height) return GW_OK;
  if (dpitch < width || spitch < width) return invalid(GW_ERROR_INVALID_VALUE, "a pitch is smaller than the width of a row");
  Op op;
  op.kind = OpKind::Copy2D;
  op.stream = s;
  op.copy = {dst, src, width, dpitch, spitch, height};
  if (copy_overlaps(op)) return invalid(GW_ERROR_INVALID_VALUE, "source and destination overlap");
  return p_->submit_copy(op, mode);
}

gwResult Device::set(void* dst, uint32_t value, uint32_t value_bytes, size_t count, StreamId s, bool blocking) {
  if (engine_lost()) return lost();
  p_->enter();
  if (const gwResult r = p_->refuse(s)) return r;
  if (!count) return GW_OK;
  Op op;
  op.kind = OpKind::Set;
  op.stream = s;
  op.set = {dst, value, value_bytes, count};
  const Place p = place_of({uintptr_t(dst), uintptr_t(dst) + count * value_bytes});
  p_->submit(op, {.pinned = p.pinned(), .foreign = !p.known}, blocking ? Impl::Start::BeforeReturn : p.pinned() || !p.known ? Impl::Start::Soon : Impl::Start::Lazy);
  return blocking ? p_->finish_window() : GW_OK;
}

gwResult Device::free_async(void* p, StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  if (!p) return GW_OK;
  if (!p_->log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  AllocInfo a;
  if (!arena_window().contains({uintptr_t(p), uintptr_t(p) + 1}) || !arena_find(uintptr_t(p), &a) || a.range.lo != uintptr_t(p)) {
    return invalid(GW_ERROR_INVALID_VALUE, "not the start of an allocation");
  }
  // Without this mark a second free, submitted while the first is pending, might hit the next owner of the memory.
  if (arena_fetch_mark(uintptr_t(p), kDying) & kDying) return invalid(GW_ERROR_INVALID_VALUE, "the memory has been freed already");
  Op op;
  op.kind = OpKind::Free;
  op.stream = s;
  op.free.p = p;
  p_->submit(op, {}, Impl::Start::Lazy);
  return GW_OK;
}
gwResult Device::unregister_async(void* p, StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  if (!p_->log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  if (const gwResult r = registry_begin_unregister(p)) return r;
  Op op;
  op.kind = OpKind::Unregister;
  op.stream = s;
  op.free.p = p;
  p_->submit(op, {.other = true}, Impl::Start::Lazy);  // the program may release the memory after a sync
  return GW_OK;
}

gwResult Device::host_fn(void (*fn)(void*), void* user, StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  if (!p_->log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  Op op;
  op.kind = OpKind::HostFn;
  op.stream = s;
  op.host = {fn, user};
  p_->start_soon(p_->append(op, {.other = true}));
  return GW_OK;
}

// ---- streams ------------------------------------------------------------------------------------------------------------------------

gwResult Device::stream_create(StreamId* out) {
  if (engine_lost()) return lost();
  {
    std::lock_guard guard(p_->log);
    if (!p_->log.open_stream(out)) return invalid(GW_ERROR_OUT_OF_MEMORY, "too many streams");
  }
  forget_reports(*out);
  return GW_OK;
}
gwResult Device::stream_destroy(StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  std::lock_guard guard(p_->log);
  if (s == 0 || !p_->log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  p_->fast.forget_stream(s);
  p_->log.close_stream(s);
  return GW_OK;
}
gwResult Device::stream_epoch(StreamId s, uint64_t* submitted, uint64_t* completed) {
  if (engine_lost()) return lost();
  const Stream* t = p_->log.stream(s);
  if (!t) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  const uint64_t done = t->completed.load(std::memory_order_acquire);  // read first, so that completed <= submitted
  if (completed) *completed = done;
  if (submitted) {
    std::lock_guard guard(p_->log);
    *submitted = t->submitted.load(std::memory_order_acquire) + p_->fast.pending(s);
  }
  return GW_OK;
}

gwResult Device::flush() {
  if (engine_lost()) return lost();
  p_->enter();
  if (!p_->log.empty()) p_->start_soon(p_->log.end());
  return GW_OK;
}
gwResult Device::sync(StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  uint64_t position = 0;
  {
    std::lock_guard guard(p_->log);
    const Stream* t = p_->log.stream(s);
    if (!t) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
    position = t->end;
  }
  p_->wait_until(position);
  return p_->finish_window();
}
gwResult Device::sync_all() {
  if (engine_lost()) return lost();
  p_->enter(config().lazy_sync && !arena_managed_allocations() ? Impl::Call::Unobserved : Impl::Call::Other);
  p_->wait_until(p_->must_have_run());
  return p_->log.empty() ? p_->finish_window() : p_->log.error.report();  // GW_LAZY_SYNC=1: the window stays open
}
gwResult Device::query(StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  uint64_t submitted, completed;
  if (const gwResult r = stream_epoch(s, &submitted, &completed)) return r;
  if (completed >= submitted) return p_->finish_window();
  flush();
  return GW_ERROR_NOT_READY;
}

gwResult Device::host_access(Range r, uint32_t mode) {
  if (engine_lost()) return lost();
  p_->enter();
  // Which launches touch the range only the planner could tell, and asking it is not cheaper than running them.
  p_->wait_until(p_->log.end());
  if (const gwResult e = p_->finish_window()) return e;
  const Lead lead;
  {
    std::lock_guard guard(p_->log);
    p_->fast.exclude_others(p_->fast.self());  // lasts until we give up the lead
  }
  p_->announce_immediate_launches();
  if (mode & GW_HOST_KEEP) {
    const Range all = arena_range(r.lo);
    if (all.size()) {
      Ledger::get().note_write(all, false);  // drops what is known and writes back what is stale, for the last time
      arena_mark(r.lo, kEscaped);
    }
  } else {
    ledger_materialise_for_host(r);
    if (mode & GW_WRITE) Ledger::get().begin_host_write(r);
  }
  return GW_OK;
}

// ---- events -------------------------------------------------------------------------------------------------------------------------

gwResult Device::event_create(gwEvent* out, uint32_t flags) {
  if (engine_lost()) return lost();
  if (flags & ~uint32_t(GW_EVENT_NO_TIMING)) return invalid(GW_ERROR_INVALID_VALUE, "unknown event flags");
  *out = new gwEvent_st(flags);
  return GW_OK;
}
gwResult Device::event_destroy(gwEvent e) {
  if (engine_lost()) return lost();
  e->release();
  return GW_OK;
}
gwResult Device::event_record(gwEvent e, StreamId s) {
  if (engine_lost()) return lost();
  p_->enter();
  if (!p_->log.stream(s)) return invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
  Op op;
  op.kind = OpKind::EventRecord;
  op.event_timing = !(e->flags & GW_EVENT_NO_TIMING);
  op.stream = s;
  e->owners.fetch_add(1, std::memory_order_relaxed);
  const uint64_t position = p_->append(op, {}, 0, [&](Op& logged, char*) {
    logged.event = {e, e->recorded.fetch_add(1, std::memory_order_relaxed) + 1};
    e->position.store(p_->log.end() + 1, std::memory_order_release);
  });
  if (!p_->may_defer || position == p_->log.head() + 1) {  // nothing is pending: it completes at once
    if (try_lead()) {
      p_->run_until(position, Impl::HostFns::No);
      release_lead();
    }
    if (p_->log.head() < position) p_->start_soon(position);
  }
  return GW_OK;
}
gwResult Device::event_query(gwEvent e) {
  if (engine_lost()) return lost();
  p_->enter();
  if (e->completed.load(std::memory_order_acquire) >= e->recorded.load(std::memory_order_acquire)) return p_->finish_window();
  flush();
  return GW_ERROR_NOT_READY;
}
gwResult Device::event_sync(gwEvent e) {
  if (engine_lost()) return lost();
  p_->enter();
  p_->wait_until(e->position.load(std::memory_order_acquire));
  return p_->finish_window();
}
gwResult Device::event_wait(StreamId s, gwEvent e) {
  if (engine_lost()) return lost();
  (void)e;                           // the log is a total order: whatever the event stands for comes first anyway
  return p_->log.stream(s) ? GW_OK : invalid(GW_ERROR_INVALID_HANDLE, "no such stream");
}
gwResult Device::event_elapsed_ns(gwEvent a, gwEvent b, uint64_t* ns) {
  if (engine_lost()) return lost();
  for (gwEvent e : {a, b}) {
    if (e->flags & GW_EVENT_NO_TIMING) return invalid(GW_ERROR_INVALID_HANDLE, "the event was created without timing");
    const uint64_t recorded = e->recorded.load(std::memory_order_acquire);
    if (!recorded) return invalid(GW_ERROR_INVALID_HANDLE, "the event has never been recorded");
    if (e->completed.load(std::memory_order_acquire) < recorded) return GW_ERROR_NOT_READY;
  }
  const uint64_t start = a->time_ns.load(std::memory_order_relaxed), end = b->time_ns.load(std::memory_order_relaxed);
  if (end < start) return invalid(GW_ERROR_INVALID_VALUE, "the second event completed before the first");
  *ns = end - start;
  return GW_OK;
}

// ---- errors and plans -----------------------------------------------------------------------------------------------------------------

gwResult Device::sticky_error() const { return engine_lost() ? GW_ERROR_NOT_INITIALIZED : p_->log.error.code(); }
gwResult Device::reset_errors() {
  if (engine_lost()) return lost();
  p_->enter();
  p_->wait_until(p_->log.end());
  p_->log.error.clear();
  return GW_OK;
}
void Device::publish_fast_plan(jit::LaunchPlan* plan, const void* stub_key) {
  if (engine_lost()) return;
  HostThread& me = p_->fast.self();
  std::lock_guard guard(p_->log);
  p_->fast.publish(me, plan, stub_key);
}
void Device::drop_fast_plans(const jit::Kernel* k) {
  if (engine_lost()) return;
  HostThread& me = p_->enter();
  bool recorded = false;
  {
    std::lock_guard guard(p_->log);
    p_->fast.exclude_others(me);
    recorded = p_->fast.forget_kernel(k);
  }
  if (recorded) p_->wait_until(p_->log.end());
}
void Device::forget_kernel_plans(const jit::Kernel* k) {
  if (engine_lost()) return;
  drop_fast_plans(k);
  p_->wait_until(p_->log.end());
  const Lead lead;
  p_->executor->forget_kernel(k);
}

}  // namespace gw::rt
