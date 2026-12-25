#include "runtime/launch_history.h"

#include <algorithm>

namespace gw::rt {

bool LaunchPattern::matches(uint64_t i, const SeenLaunch& l) const {
  if (!period || !step[i % period].same_step(l)) return false;
  uint64_t differs = 0;
  for (uint32_t w = 0; w < l.nwords; w++) differs |= word(i, w) ^ l.words[w];
  return differs == 0;
}

void LaunchPattern::rewind(uint64_t n) {
  const uint64_t iterations = (n + period - 1) / period;  // go back that many, which may be too far by less than one iteration
  for (uint32_t k = 0; k < period; k++) {
    for (uint32_t w = 0; w < step[k].nwords; w++) step[k].words[w] -= iterations * stride[k][w];
  }
  const auto excess = uint32_t(iterations * period - n);
  if (!excess) return;
  for (uint32_t k = 0; k < excess; k++) {  // these come one iteration later, behind the others
    for (uint32_t w = 0; w < step[k].nwords; w++) step[k].words[w] += stride[k][w];
  }
  std::rotate(step, step + excess, step + period);
  std::rotate(stride, stride + excess, stride + period);
}

// Did every word of the latest launch advance by the same amount as one period earlier?
bool LaunchHistory::continues(uint32_t period) const {
  const SeenLaunch &a = back(0), &b = back(period), &c = back(2 * period);
  if (a.plan != b.plan || !a.same_step(b) || !b.same_step(c)) return false;
  uint64_t differs = 0;
  for (uint32_t w = 0; w < a.nwords; w++) differs |= (a.words[w] - b.words[w]) ^ (b.words[w] - c.words[w]);
  return differs == 0;
}

uint32_t LaunchHistory::add(const SeenLaunch& l) {
  if (!ring_) ring_ = std::make_unique_for_overwrite<SeenLaunch[]>(kSize);
  if (count_ == 0) std::fill(std::begin(run_), std::end(run_), 0);
  ring_[count_ % kSize] = l;
  count_++;
  uint32_t found = 0;
  for (uint32_t p = 1; p <= LaunchLoop::kMaxPeriod && 2 * p < count_; p++) {
    run_[p] = continues(p) ? run_[p] + 1 : 0;
    if (!found && run_[p] >= p) found = p;
  }
  return found;
}

void LaunchHistory::predict(uint32_t period, LaunchPattern* out) const {
  out->period = period;
  for (uint32_t k = 0; k < period; k++) {
    const SeenLaunch &last = back(period - 1 - k), &before = back(2 * period - 1 - k);
    SeenLaunch& next = out->step[k];
    next = last;
    next.est_ns = std::max(last.est_ns, before.est_ns);  // the answers of the executor are missing now and then
    next.company = last.company || before.company;
    next.writes_host = last.writes_host || before.writes_host;
    for (uint32_t w = 0; w < GW_FAST_WORDS; w++) {
      out->stride[k][w] = w < last.nwords ? last.words[w] - before.words[w] : 0;
      next.words[w] = w < last.nwords ? last.words[w] + out->stride[k][w] : 0;
    }
  }
}

}  // namespace gw::rt
