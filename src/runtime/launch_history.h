// launch_history.h - finds the pattern in a stream of launches. Private to src/runtime. No threads, no device: pure bookkeeping.
#pragma once
#include <array>
#include <cstdint>
#include <memory>

#include "runtime/op.h"

namespace gw::rt {

// A launch as the recorder sees it, with its parameters cut into 8-byte words.
struct SeenLaunch {
  jit::LaunchPlan* plan;
  const void* stub;
  StreamId stream;
  uint32_t contract, nwords;
  float est_ns;                      // 0: unknown
  bool company;                      // the executor would like to plan it together with its neighbours
  bool writes_host;                  // may write memory that the program can look at any time
  uint64_t words[GW_FAST_WORDS];     // zero from nwords on

  // Can the two be the same step of a loop?
  bool same_step(const SeenLaunch& o) const {
    return plan == o.plan && stub == o.stub && stream == o.stream && contract == o.contract && nwords == o.nwords;
  }
};

// A loop of launches: launch i is step[i % period] with words step.words[w] + (i / period) * stride[w], in 64-bit arithmetic.
struct LaunchPattern {
  uint32_t period = 0;
  SeenLaunch step[LaunchLoop::kMaxPeriod];
  std::array<uint64_t, GW_FAST_WORDS> stride[LaunchLoop::kMaxPeriod];

  uint64_t word(uint64_t i, uint32_t w) const { return step[i % period].words[w] + i / period * stride[i % period][w]; }
  bool matches(uint64_t i, const SeenLaunch& l) const;
  // Numbers the launches from an earlier one on: launch n becomes what launch 0 was.
  void rewind(uint64_t n);
};

class LaunchHistory {
 public:
  void clear() { count_ = 0; }
  uint64_t count() const { return count_; }
  // Adds a launch. Returns the smallest period with which the last three periods agree, 0 if there is none.
  uint32_t add(const SeenLaunch& l);
  // For a period that add() has just returned: how many launches, up to the last one, belong to the loop,
  uint64_t regular(uint32_t period) const { return uint64_t(run_[period]) + 2 * period; }
  // and what comes next if it goes on like this.
  void predict(uint32_t period, LaunchPattern* out) const;

 private:
  static constexpr uint32_t kSize = 256;
  static_assert(kSize > 3 * LaunchLoop::kMaxPeriod);
  const SeenLaunch& back(uint64_t n) const { return ring_[(count_ - 1 - n) % kSize]; }  // 0: the latest
  bool continues(uint32_t period) const;

  uint64_t count_ = 0;
  std::unique_ptr<SeenLaunch[]> ring_;
  uint32_t run_[LaunchLoop::kMaxPeriod + 1];  // how many launches in a row were what a loop of this period predicted
};

}  // namespace gw::rt
