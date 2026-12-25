// See sort_action.h.
#include "lift/sort_action.h"

#include <string.h>

#include <atomic>

#include "base/env.h"
#include "ghostwarp/prim.h"
#include "lift/patterns.h"
#include "planner/bulk.h"
#include "planner/planner.h"
#include "runtime/arena.h"

namespace gw::lift {
namespace {

using Key = SortStep::Key;
constexpr uint32_t kFlushesSubnormals = 0x8040;  // MXCSR: flush to zero, denormals are zeros

const char* name_of(Key k) {
  switch (k) {
    case Key::I32: return "int32";
    case Key::U32: return "uint32";
    case Key::I64: return "int64";
    case Key::U64: return "uint64";
    case Key::F32: return "fp32";
    case Key::F64: return "fp64";
  }
  return "";
}

// Keys whose place depends on the network, because comparisons do not tell the order: NaNs, negative zeros, and subnormals if they are taken for zeros.
template <class Bits> bool has_ambiguous_keys(const Bits* keys, int64_t n, Bits infinity, bool flushes) {
  constexpr Bits kSign = Bits(1) << (8 * sizeof(Bits) - 1);
  const Bits smallest_normal = infinity & (~infinity + 1);
  Bits found = 0;
  for (int64_t i = 0; i < n; i++) {
    const Bits size = keys[i] & ~kSign;
    found |= Bits(size > infinity) | Bits(keys[i] == kSign) | (Bits(flushes) & Bits(size != 0) & Bits(size < smallest_normal));
  }
  return found != 0;
}

class SortAction final : public planner::Action {
 public:
  explicit SortAction(SortJob job) : job_(std::move(job)), n_(size_t(1) << job_.log_n), bytes_(n_ * size_t(bytes_of(job_.key))) {}

  planner::ActionInfo info() const override {
    planner::ActionInfo i;
    i.pass = "lift";
    i.backend = "lifted";
    i.detail = std::string("sort: ") + std::to_string(n_) + " " + name_of(job_.key) + " keys, " + std::to_string(job_.launches.size()) + " launches";
    for (const rt::LaunchOp& op : job_.launches) i.threads += op.launch.nblocks * op.launch.threads_per_block;
    i.threads_skipped = i.threads;
    i.est_ns = config().check ? 0 : prim::estimate_ns("sort_keys", n_, size_t(bytes_of(job_.key)));
    return i;
  }

  rt::Fault run(planner::ExecEnv& env) override {
    void* const keys = reinterpret_cast<void*>(job_.keys);
    const Range allocation = rt::arena_range(job_.keys);
    // Launches that would fault do so by themselves: what they have done before then is visible.
    if (job_.record->state.load(std::memory_order_relaxed) == SortRecord::Wrong || job_.keys < allocation.lo || job_.keys + bytes_ > allocation.hi) return run_plain(env);
    bool ambiguous = false;
    if (const rt::Fault f = look_for_ambiguous_keys(&ambiguous)) return f;
    if (ambiguous) return run_plain(env);

    const bool test = job_.record->state.load(std::memory_order_relaxed) == SortRecord::Untested;
    const size_t scratch_bytes = prim::sort_scratch(n_, size_t(bytes_of(job_.key)), 0);
    const rt::ScratchLease temporary(bytes_), scratch(scratch_bytes), copy(test ? bytes_ : 0);
    if (!temporary.data() || (scratch_bytes && !scratch.data()) || (test && !copy.data())) return run_plain(env);
    const prim::Ctx context{scratch.data(), scratch_bytes, 0};
    if (!test) return rt::fault_trap(sort(context, keys, temporary.data()));

    if (const rt::Fault f = planner::bulk_copy(copy.data(), keys, bytes_)) return f;
    if (const rt::Fault f = run_plain(env)) return f;
    if (sort(context, copy.data(), temporary.data()) != GW_OK) return rt::kNoFault;  // the launches have done their work
    bool same = false;
    if (const rt::Fault f = compare(copy.data(), &same)) return f;
    job_.record->state.store(same ? SortRecord::Trusted : SortRecord::Wrong, std::memory_order_relaxed);
    if (!same) log(0, "lift: %zu launches of %s do not sort. They run as submitted. Please report this", job_.launches.size(), job_.launches[0].plan->info->name.c_str());
    return rt::kNoFault;
  }

 private:
  rt::Fault run_plain(planner::ExecEnv& env) {
    for (const rt::LaunchOp& op : job_.launches)
      if (const rt::Fault f = planner::run_launch(op, nullptr, env)) return f;
    return rt::kNoFault;
  }

  template <class K> gwResult sort_as(const prim::Ctx& c, void* keys, void* temporary) const {
    return prim::sort_keys<K>(c, static_cast<K*>(keys), static_cast<K*>(temporary), n_, 0, int(8 * sizeof(K)), job_.descending);
  }
  gwResult sort(const prim::Ctx& c, void* keys, void* temporary) const {
    switch (job_.key) {
      case Key::I32: return sort_as<int32_t>(c, keys, temporary);
      case Key::U32: return sort_as<uint32_t>(c, keys, temporary);
      case Key::I64: return sort_as<int64_t>(c, keys, temporary);
      case Key::U64: return sort_as<uint64_t>(c, keys, temporary);
      case Key::F32: return sort_as<float>(c, keys, temporary);
      case Key::F64: return sort_as<double>(c, keys, temporary);
    }
    return GW_ERROR_NOT_SUPPORTED;
  }

  // Calls f(first byte, number of bytes, flag) for pieces of the keys, on all slots.
  template <class F> rt::Fault for_pieces(const F& f) const {
    constexpr int64_t kPiece = 1 << 16;
    const int64_t pieces = (int64_t(bytes_) + kPiece - 1) / kPiece;
    return parallel(pieces, 0x1F80, [&](int64_t i, uint32_t) { f(size_t(i * kPiece), std::min<size_t>(kPiece, bytes_ - size_t(i * kPiece))); });
  }
  rt::Fault look_for_ambiguous_keys(bool* ambiguous) const {
    if (job_.key != Key::F32 && job_.key != Key::F64) return rt::kNoFault;
    bool flushes = false;
    for (const rt::LaunchOp& op : job_.launches) flushes |= (op.plan->mxcsr & kFlushesSubnormals) != 0;
    std::atomic<bool> found{false};
    const rt::Fault f = for_pieces([&](size_t at, size_t bytes) {
      const uintptr_t p = job_.keys + at;
      const bool here = job_.key == Key::F32 ? has_ambiguous_keys(reinterpret_cast<const uint32_t*>(p), int64_t(bytes / 4), 0x7F800000u, flushes)
                                             : has_ambiguous_keys(reinterpret_cast<const uint64_t*>(p), int64_t(bytes / 8), uint64_t(0x7FF) << 52, flushes);
      if (here) found.store(true, std::memory_order_relaxed);
    });
    *ambiguous = found.load();
    return f;
  }
  rt::Fault compare(const void* expected, bool* same) const {
    std::atomic<bool> differ{false};
    const rt::Fault f = for_pieces([&](size_t at, size_t bytes) {
      if (memcmp(reinterpret_cast<const char*>(job_.keys) + at, static_cast<const char*>(expected) + at, bytes) != 0) differ.store(true, std::memory_order_relaxed);
    });
    *same = !differ.load();
    return f;
  }

  SortJob job_;
  size_t n_, bytes_;
};

}  // namespace

std::unique_ptr<planner::Action> make_sort_action(SortJob job) { return std::make_unique<SortAction>(std::move(job)); }

}  // namespace gw::lift
