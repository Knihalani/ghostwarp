// plain.h - the plain path in pieces: how a launch is cut into chunks and run. Private to the planner and its passes.
//
// run_launch() in planner.h is the whole path. Passes that only want a different cut or other variants use the pieces.
#pragma once
#include <cstdint>

#include "planner/planner.h"

namespace gw::planner {

// What the plain path did, for reports and learning.
struct RunInfo {
  const char* backend = "";
  uint32_t lanes = 1, slots = 1;     // SIMD lanes per tile row, workers the launch was cut for
  uint32_t used_contract = 0;
  bool denormals = false;
  uint64_t ns = 0;                   // wall time of the region
};

// A launch cut into chunks that may run in any order (unless the kernel may spin). Every variant that runs the launch uses the same cut, so that
// variants can be mixed chunk by chunk.
struct Cut {
  uint32_t chunks = 1;
  bool boxes = false;                // chunks are boxes of global ids, run by the Box entry; else ranges of blocks
  uint64_t blocks_per_chunk = 1;     // !boxes
  uint32_t extent[3] = {1, 1, 1};    // boxes: threads per axis of the whole launch
  uint32_t step[3] = {1, 1, 1};      // boxes: threads per axis of one chunk
  uint32_t shift[3] = {0, 0, 0};     // boxes: the first chunk along an axis is this much shorter, which puts all other edges on cache line boundaries
  uint32_t count[3] = {1, 1, 1};     // boxes: chunks per axis
  uint64_t threads_per_chunk = 1;    // upper bound

  GwBox box(uint32_t chunk) const;
};

// chunk_ns: wanted length of a chunk. est: single-core estimate of the whole launch. slots: workers that will take part.
Cut cut_launch(const rt::LaunchOp& op, const jit::CodeTraits& traits, bool has_box, const analysis::ConcreteFootprint* fp, jit::Estimate est, uint32_t slots);

// Runs the launch with the given variants. Reserves worker memory, opens the region, reports to the tuner.
rt::Fault run_choice(const rt::LaunchOp& op, const jit::Choice& choice, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info);

// A range of blocks, or a box, on the calling worker, in as many calls as CodeTraits::max_threads_per_call asks for. For region functions.
void run_blocks(const jit::Variant& v, const GwLaunch& launch, WorkerCtx* ctx, uint64_t begin, uint64_t end);
void run_box(const jit::Variant& v, const GwLaunch& launch, WorkerCtx* ctx, const GwBox& box);

// run_launch() with a record of what happened.
rt::Fault run_launch(const rt::LaunchOp& op, const analysis::ConcreteFootprint* fp, ExecEnv& env, RunInfo* info);

}  // namespace gw::planner
