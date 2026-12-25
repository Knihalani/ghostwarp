// Teams: a region in which every part is a thread that may wait for the others.
#include <immintrin.h>
#include <sched.h>

#include <algorithm>

#include "base/cpu.h"
#include "base/status.h"
#include "runtime/pool_internal.h"

namespace gw::rt {
namespace {

// Spins, and gives up the CPU when it takes long: the thread waited for may need it. Unwinds if the team has failed.
template <class Condition> void wait_until(Condition holds) {
  uint64_t since = 0;
  for (uint32_t i = 1; !holds(); i++) {
    if (Pool::get().failure()) abandon(Pool::get().failure());
    _mm_pause();
    if (i % 64) continue;
    if (!since) since = tsc();
    else if (tsc() - since > 20'000) sched_yield();  // about 10 us
  }
}

class PoolTeam final : public Team {
 public:
  void begin(uint32_t ranks) {
    ranks_ = ranks;
    team_++;
    released_.store(0, std::memory_order_relaxed);
    counter_.store(0, std::memory_order_relaxed);
  }
  // Every rank resets its own line, so that the leader need not touch them all. Others recognise a line that has not been reset by the old team number.
  void enter(uint32_t rank) {
    Progress& me = progress_[rank];
    me.step.store(0, std::memory_order_relaxed);
    me.arrived.store(0, std::memory_order_relaxed);
    me.team.store(team_, std::memory_order_release);
  }

  void wait(uint32_t rank) override {
    Progress& me = progress_[rank];
    const uint64_t round = me.arrived.load(std::memory_order_relaxed) + 1;
    me.arrived.store(round, std::memory_order_release);
    if (rank != 0) return wait_until([&] { return released_.load(std::memory_order_acquire) >= round; });
    for (uint32_t r = 1; r < ranks_; r++) wait_until([&] { return value(progress_[r], progress_[r].arrived) >= round; });
    counter_.store(0, std::memory_order_relaxed);
    released_.store(round, std::memory_order_release);
  }
  bool steal(uint32_t* index, uint32_t limit) override {
    if (Pool::get().failure()) abandon(Pool::get().failure());
    const uint64_t i = counter_.fetch_add(1, std::memory_order_relaxed);
    if (i >= limit) return false;
    *index = uint32_t(i);
    return true;
  }
  void post(uint32_t rank, uint64_t step) override {
    if (Pool::get().failure()) abandon(Pool::get().failure());
    progress_[rank].step.store(step, std::memory_order_release);
  }
  void await(uint32_t rank, uint64_t step) override {
    wait_until([&] { return value(progress_[rank], progress_[rank].step) >= step; });
  }

 private:
  struct alignas(128) Progress { std::atomic<uint64_t> team{0}, step{0}, arrived{0}; };
  uint64_t value(const Progress& p, const std::atomic<uint64_t>& field) const {
    return p.team.load(std::memory_order_acquire) == team_ ? field.load(std::memory_order_acquire) : 0;
  }

  uint32_t ranks_ = 1;
  uint64_t team_ = 0;
  Progress progress_[kMaxSlots];
  alignas(128) std::atomic<uint64_t> released_{0};
  alignas(128) std::atomic<uint64_t> counter_{0};
};

// One rank only, or a team inside a region.
class SoloTeam final : public Team {
 public:
  void wait(uint32_t) override { next_ = 0; }
  bool steal(uint32_t* index, uint32_t limit) override {
    if (next_ >= limit) return false;
    *index = next_++;
    return true;
  }
  void post(uint32_t, uint64_t step) override { step_ = std::max(step_, step); }
  void await(uint32_t, uint64_t step) override { GW_CHECK_INTERNAL(step_ >= step); }  // nobody else could make it true

 private:
  uint32_t next_ = 0;
  uint64_t step_ = 0;
};

struct Call { TeamFn fn; void* ctx; uint32_t ranks; PoolTeam* team; };

// Our own service thread takes slot 0 while a pool thread leads a team that needs every slot. A host thread may sit there already, but it leaves when it
// likes, so the stand-in keeps trying until the team is done.
struct StandIn {
  std::atomic<bool> wanted{true}, gone{false};
  static void run(void* p) {
    auto& self = *static_cast<StandIn*>(p);
    if (!t_thread.prepared) prepare_thread_for_faults();
    std::atomic<uint32_t>& seat = Pool::get().helper_seat();
    while (self.wanted.load(std::memory_order_acquire)) {
      uint32_t nobody = 0;
      if (seat.compare_exchange_strong(nobody, thread_tag(), std::memory_order_acquire)) {
        while (self.wanted.load(std::memory_order_acquire)) if (!Pool::get().help()) sched_yield();
        release_tiles();
        seat.store(0, std::memory_order_release);
      }
      sched_yield();
    }
    self.gone.store(true, std::memory_order_release);
  }
};

}  // namespace

Fault run_team(uint32_t ranks, TeamFn fn, void* ctx, const RegionOptions& opt) {
  if (ranks <= 1 || in_region()) {
    struct Solo { TeamFn fn; void* ctx; } solo{fn, ctx};
    return run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t) {
      SoloTeam team;
      const Solo& s = *static_cast<Solo*>(c);
      s.fn(s.ctx, 0, 1, team);
    }, &solo, opt);
  }
  if (engine_lost()) return fault_trap(GW_ERROR_NOT_INITIALIZED);
  Pool& pool = Pool::get();
  GW_CHECK_INTERNAL(ranks <= pool.slots());
  static PoolTeam* const team = new PoolTeam;  // used by the leader, of whom there is one
  const Lead lead;

  // A pool thread that leads can count on slots 1.. only, but all ranks must run at the same time.
  StandIn stand_in;
  const bool short_of_one = is_pool_thread() && ranks == pool.slots();
  if (short_of_one) service_post(StandIn::run, &stand_in);

  team->begin(ranks);
  Call call{fn, ctx, ranks, team};
  const Fault f = pool.run(ranks, 1, [](void* c, uint32_t begin, uint32_t end, uint32_t) {
    const Call& call = *static_cast<Call*>(c);
    for (uint32_t rank = begin; rank < end; rank++) {
      call.team->enter(rank);
      call.fn(call.ctx, rank, call.ranks, *call.team);
    }
  }, &call, opt, true);

  if (short_of_one) {
    stand_in.wanted.store(false, std::memory_order_release);
    while (!stand_in.gone.load(std::memory_order_acquire)) sched_yield();
  }
  return f;
}

}  // namespace gw::rt
