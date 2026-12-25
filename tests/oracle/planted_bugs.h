// planted_bugs.h - mistakes that a vectorising JIT or a launch planner plausibly makes, for scoring the fuzzers.
//
// gwref itself is compiled without them: planted() is constant false. gwref_bugged is the same program compiled with GWREF_PLANTED_BUGS; it plays
// the engine, with the bug named in the environment variable GWREF_BUG switched on. tests/fuzz/score.py counts which generator finds which bug.
// Every engine bug that the fuzzers missed gets an entry here before it is fixed.
#pragma once
#include <string_view>

namespace gwref {

// X(identifier, name, what the engine does wrong)
#define GWREF_BUGS(X)                                                                                     \
  X(ShrWraps, "shr-wraps", "shr.s uses the shift amount modulo the width, as x86 does")                   \
  X(ShlWraps, "shl-wraps", "shl uses the shift amount modulo the width, as x86 does")                     \
  X(CvtNan, "cvt-nan", "float to integer gives INT_MIN for NaN, as cvttps2dq does")                       \
  X(MinMaxNan, "minmax-nan", "min/max return the second operand if one is NaN, as minps does")            \
  X(MinMaxZero, "minmax-zero", "min/max do not order -0 and +0")                                          \
  X(UnorderedCompare, "unordered-compare", "the unordered comparisons are false for NaN")                 \
  X(Daz, "daz", "subnormal operands count as zero")                                                       \
  X(ShuffleEdge, "shuffle-edge", "shfl is wrong in the last lane of a 16-lane vector")                    \
  X(TailBarrier, "tail-barrier", "the lanes of an incomplete last vector run through barriers")           \
  X(LostAtomic, "lost-atomic", "one atomic update in 97 is lost")                                         \
  X(MulHiSigned, "mulhi-signed", "mul.hi.u32 multiplies as signed")                                       \
  X(RemFloor, "rem-floor", "rem.s has the sign of the divisor")                                           \
  X(LaneMask, "lane-mask", "lane 31 sometimes ignores its branch mask")                                   \
  X(LoadSignExtends, "load-sign", "ld.u8 sign-extends")                                                   \
  X(DoubleRounding, "double-rounding", "s64 to f32 goes through f64")                                     \
  X(SplitFma, "split-fma", "fma rounds twice")                                                            \
  X(StridedCache, "strided-cache", "3*tid is replaced by a cached vector with stride 1 above lane 16")    \
  X(ShuffleClamp, "shuffle-clamp", "shfl ignores the clamp operand")                                      \
  X(VoteInactive, "vote-inactive", "a ballot counts lanes that have already returned")                    \
  X(StaleScalar, "stale-scalar", "a kernel launched twice keeps the scalars it was specialised for")      \
  X(StaleConstant, "stale-constant", "a launch sees module constants as they were one write ago")         \
  X(StaleGrid, "stale-grid", "nctaid is folded for the first grid of a kernel")                           \
  X(ShortStruct, "short-struct", "only the first 16 bytes of a struct parameter arrive")                  \
  X(LostHostWrite, "lost-host-write", "the launch after a host write still sees the old contents")        \
  X(ElideRepeat, "elide-repeat", "a launch identical to its predecessor is skipped")                      \
  X(EarlyCopy, "early-copy", "a copy runs before the launch submitted just before it")                    \
  X(EarlyFree, "early-free", "memory is recycled before the last launch that uses it has run")            \
  X(PartialOverwrite, "partial-overwrite", "a launch is dropped if a later one writes the same buffer")   \
  X(PrintfAlign, "printf-align", "8-byte printf arguments are read at 4-byte alignment")                  \
  X(EndPointer, "end-pointer", "a pointer to the end of a buffer is taken for its start")                 \
  X(LostUnlock, "lost-unlock", "work inside a spin lock is not exclusive between lanes")

enum class Bug {
  None,
#define X(id, name, what) id,
  GWREF_BUGS(X)
#undef X
};

#ifdef GWREF_PLANTED_BUGS
Bug active_bug();  // from GWREF_BUG, read once
inline bool planted(Bug b) { return active_bug() == b; }
#else
constexpr bool planted(Bug) { return false; }
#endif

}  // namespace gwref
