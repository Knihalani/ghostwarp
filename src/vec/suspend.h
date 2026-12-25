// suspend.h - threads that wait. Private to vec.
//
// A tile can run through a barrier only if it is the whole block. Otherwise a thread stops there: it saves what it still needs, notes where it is and ends; the
// loops around the tiles start it again when all threads of the block have arrived. This is done on the scalar kernel, before vectorisation: a barrier
// becomes "save; park(k); return", and the rest of the kernel is reached through a dispatch on the state at the top. So it needs no special support for
// threads that arrive in different iterations of a loop, or not at all: those are ordinary divergent branches. The number of suspend points is not limited.
#pragma once
#include <vector>

#include "vec/tile.h"

namespace gw::vec {

class ShapeAnalysis;
class Plan;

struct SuspendPoint {
  enum Kind : uint8_t {
    Barrier,  // continue when all threads of the block that have not returned wait at the same site
    Warp,     // one-thread tiles only: a warp operation. Continue when no thread of the warp can run, with all threads of the warp that wait at this point
    Strip,    // cache blocking: continue when all tiles of the call have come this far, or at once
    Yield,    // continue whenever it is this thread's turn
  } kind = Barrier;
  int site = 0;             // number of the call in the prepared kernel. Copies of a call have the site of the original
  bool all_arrive = false;  // threads that do not arrive have returned
};

struct ContextSlot {
  enum Scope : uint8_t { PerTile, PerRow, PerThread } scope = PerThread;
  llvm::Type* type = nullptr;
  uint64_t offset = 0;      // from the start of the tile's context
};

struct SuspendPlan {
  std::vector<SuspendPoint> points;  // state k continues at points[k - 1]
  std::vector<ContextSlot> slots;
  uint64_t context_bytes = 0;
};

// Splits `f` at all barriers. `shapes` and `plan` describe `f` as it is, with its barriers; both are stale afterwards, and finish_cfg() has to run again.
SuspendPlan split_at_suspensions(llvm::Function& f, const TileConfig& config, const ShapeAnalysis& shapes, const Plan& plan);

// Can the tile run through all barriers? Then removes them: reductions become reductions over the tile.
bool barriers_are_uniform(const llvm::Function& f, const Plan& plan);
void remove_barriers(llvm::Function& f);

}  // namespace gw::vec
