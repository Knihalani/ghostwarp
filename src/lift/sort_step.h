// sort_step.h - launches that are steps of a bitonic sorting network. Private to lift.
//
// GPU programs sort with a few hundred launches of one kernel, each of which compares pairs of keys at one distance. No single launch is an algorithm, but the whole
// sequence is a sort. sort_step() proves what one launch does; SortSequence follows a sequence of steps and says when the keys are sorted.
#pragma once
#include <cstdint>
#include <optional>

#include "lift/evaluate.h"

namespace gw::lift {

// Compares and exchanges keys in place. With h = 2^distance and blocks of 2h keys:
//   straight:  key p with key p + h, for all p in the lower half of a block
//   mirrored:  key p with the key as far from the end of the block as p is from its start
// Afterwards the lower position has the smaller key ("up") or the larger one ("down"), depending on bit `selector` of p only.
struct SortStep {
  enum class Key : uint8_t { I32, U32, I64, U64, F32, F64 };
  Key key = Key::I32;
  int slot = 0;                        // the pointer, and the byte offset of the first key from it
  int64_t at = 0;
  int log_n = 0;                       // 2^log_n keys, each of which takes part
  int distance = 0;
  bool mirrored = false;
  int selector = 0;                    // > distance; log_n if all pairs have the same direction
  bool down[2] = {};                   // where the bit is 0, where it is 1
};
inline int64_t bytes_of(SortStep::Key k) { return k == SortStep::Key::I32 || k == SortStep::Key::U32 || k == SortStep::Key::F32 ? 4 : 8; }

// Null if the launch is anything else. For fp keys the step is only this if no key is a NaN or a negative zero (or a subnormal, if the kernel takes those for zeros):
// comparisons see no difference between the two zeros, so where they end up depends on the network.
std::optional<SortStep> sort_step(const Summary& s);

// Sorted blocks grow from one key to all of them. Batcher: if a block of 2^b keys consists of two halves that are sorted in opposite directions, then straight steps
// at the distances 2^(b-1), .., 2, 1, all in one direction, sort the block in that direction. If the halves are sorted in the same direction, the first step has to be
// mirrored.
class SortSequence {
 public:
  // The next step. False: these steps do not sort, start again.
  bool add(const SortStep& s);
  bool sorted() const { return started_ && size_ == log_n_ && next_ < 0; }
  bool descending() const { return down_[0]; }

 private:
  bool started_ = false;
  SortStep::Key key_ = SortStep::Key::I32;
  int log_n_ = 0;
  int size_ = 0;                       // blocks of 2^size_ keys are being sorted, or are sorted if next_ < 0
  int next_ = -1;                      // distance of the next step
  bool down_[2] = {};                  // direction of blocks with an even and with an odd number
};

}  // namespace gw::lift
