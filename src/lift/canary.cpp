// See canary.h.
#include "lift/canary.h"

#include <string.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include "lift/patterns.h"
#include "planner/bulk.h"
#include "planner/plain.h"
#include "planner/ranges.h"

namespace gw::lift {
namespace {

constexpr uint32_t kSamples = 4;
constexpr double kShare = 0.1;         // of the time of the launch as written
constexpr double kNsPerByte = 0.3;     // two copies, and a comparison

template <class T> T load_as(const char* p) {
  T v;
  memcpy(&v, p, sizeof v);
  return v;
}
template <class T> bool both_nan(const char* a, const char* b) { return std::isnan(load_as<T>(a)) && std::isnan(load_as<T>(b)); }
template <class T> double largest(const char* p, size_t bytes) {
  double m = 0;
  for (size_t i = 0; i + sizeof(T) <= bytes; i += sizeof(T))
    if (const double v = std::fabs(double(load_as<T>(p + i))); std::isfinite(v)) m = std::max(m, v);
  return m;
}
// Are 8 bytes the same, for all we know about their type? limit: allowed difference of floats and doubles; 0: exact, but for the payload of NaNs.
bool same_word(const char* got, const char* want, double limit32, double limit64) {
  if (memcmp(got, want, 8) == 0 || both_nan<double>(got, want)) return true;
  if (limit64 > 0 && std::fabs(load_as<double>(got) - load_as<double>(want)) <= limit64) return true;
  for (int half = 0; half < 8; half += 4) {
    if (memcmp(got + half, want + half, 4) == 0 || both_nan<float>(got + half, want + half)) continue;
    if (!(std::fabs(double(load_as<float>(got + half)) - double(load_as<float>(want + half))) <= limit32)) return false;
  }
  return true;
}
// Padded to whole words: ranges need not be multiples of 8 bytes long.
bool same_bytes(const char* got, const char* want, size_t bytes, double limit32, double limit64) {
  size_t i = 0;
  for (; i + 8 <= bytes; i += 8)
    if (!same_word(got + i, want + i, limit32, limit64)) return false;
  if (i == bytes) return true;
  char a[8] = {}, b[8] = {};
  memcpy(a, got + i, bytes - i);
  memcpy(b, want + i, bytes - i);
  return same_word(a, b, limit32, 0);
}

}  // namespace

Canary::Canary(const LiftedPlan& plan, const uint64_t* slots, const rt::LaunchOp& op, double plain_ns) : plan_(plan), op_(op) {
  if (!plan.repeatable) return;
  planner::RangeSet written;
  for (const LiftPlan::Span& s : plan.spans)
    if (s.write && s.lo < s.hi) written.add({uintptr_t(slots[s.slot]) + uintptr_t(s.lo), uintptr_t(slots[s.slot]) + uintptr_t(s.hi)});
  written_ = written.ranges();
  for (const Range& r : written_) bytes_ += r.size();
  const double budget = plain_ns * kShare - double(bytes_) * kNsPerByte;
  if (budget > 0) samples_ = uint32_t(std::min<double>(kSamples, budget / (plain_ns / double(op.launch.nblocks))));
}

rt::Fault Canary::copy(rt::ScratchLease& to) {
  char* at = static_cast<char*>(to.data());
  for (const Range& r : written_) {
    if (const rt::Fault f = planner::bulk_copy(at, reinterpret_cast<const void*>(r.lo), r.size())) return f;
    at += r.size();
  }
  return rt::kNoFault;
}
rt::Fault Canary::before() {
  before_ = rt::ScratchLease(bytes_);
  after_ = rt::ScratchLease(bytes_);
  if (before_.data() && after_.data()) return copy(before_);
  samples_ = 0;                        // no memory for it: not worth failing the launch
  return rt::kNoFault;
}
rt::Fault Canary::undo() {
  const char* at = static_cast<const char*>(before_.data());
  for (const Range& r : written_) {
    if (const rt::Fault f = planner::bulk_copy(reinterpret_cast<void*>(r.lo), at, r.size())) return f;
    at += r.size();
  }
  return rt::kNoFault;
}

// One block out of each of `samples_` equal parts of the launch.
rt::Fault Canary::run_samples(planner::ExecEnv& env, uint64_t seed, bool* ran) {
  *ran = false;
  const auto choice = env.tuner.choose(*op_.plan, op_.launch, nullptr);
  if (!choice.ok()) return rt::kNoFault;  // nothing to compare with
  const uint32_t threads = op_.launch.threads_per_block;
  if (rt::reserve_worker_memory(op_.launch.shared_bytes, choice->frame_bytes(threads, threads), 0) != GW_OK) return rt::kNoFault;
  uint64_t block[kSamples];
  for (uint32_t i = 0; i < samples_; i++) {
    const uint64_t first = op_.launch.nblocks * i / samples_, end = op_.launch.nblocks * (i + 1) / samples_;
    block[i] = first + hash_combine(seed, i) % (end - first);
  }
  *ran = true;
  return parallel(samples_, op_.plan->mxcsr,
                  [&](int64_t i, uint32_t slot) { planner::run_blocks(*choice->v[0], op_.launch, &rt::worker_ctx(slot), block[i], block[i] + 1); });
}
rt::Fault Canary::compare(bool* same) {
  constexpr int64_t kPiece = 1 << 16;
  const bool relaxed = plan_.used_contract != 0, doubles = op_.plan->info->uses_f64;
  std::atomic<bool> equal{true};
  const char* want = static_cast<const char*>(after_.data());
  for (const Range& r : written_) {
    // The largest value of the range is the scale of the tolerance. `want` is private memory, so it may be read out here.
    const double limit32 = relaxed ? 2e-4 * largest<float>(want, r.size()) : 0, limit64 = relaxed && doubles ? 1e-9 * largest<double>(want, r.size()) : 0;
    const int64_t pieces = (int64_t(r.size()) + kPiece - 1) / kPiece;
    const rt::Fault f = parallel(pieces, 0x1F80, [&](int64_t i, uint32_t) {
      const size_t at = size_t(i * kPiece), n = std::min<size_t>(kPiece, r.size() - at);
      if (equal.load(std::memory_order_relaxed) && !same_bytes(reinterpret_cast<const char*>(r.lo) + at, want + at, n, limit32, limit64)) equal.store(false);
    });
    if (f) return f;
    want += r.size();
  }
  *same = equal.load();
  return rt::kNoFault;
}
rt::Fault Canary::check(planner::ExecEnv& env, uint64_t seed, bool* right) {
  *right = true;
  bool ran = false;
  if (const rt::Fault f = copy(after_)) return f;
  if (const rt::Fault f = run_samples(env, seed, &ran)) return f;
  return ran ? compare(right) : rt::kNoFault;
}

}  // namespace gw::lift
