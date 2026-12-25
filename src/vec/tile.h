// tile.h - what a tile is, and the interface between tile functions and the loops around them. Private to vec.
//
// A tile function runs `rows x parts x lanes` GPU threads together. The vectoriser makes them out of a prepared kernel, the scalar back end makes one that runs
// a single thread. entries.cpp builds the entry points of base/abi.h around either kind.
#pragma once
#include <llvm/ADT/ArrayRef.h>

#include <cstdint>

#include "base/types.h"
#include "vec/ir_util.h"

namespace gw::vec {

// How the lanes of a tile map to threads.
enum class Space : uint8_t {
  Grid,    // the global id: lanes follow it along `axis`, rows along `row_axis`. Only for kernels that use their position in no other way
  Block,   // the same with tid inside one block
  Linear,  // lanes are consecutive linear thread indices of one block, across the ends of its x rows. For warps in blocks whose width is no multiple of 32
  List,    // arbitrary threads: their global ids come from three arrays
};

struct TileConfig {
  Space space = Space::Grid;
  int lanes = 16, parts = 2, rows = 1;
  int axis = 0, row_axis = 1;
  bool masked = false;       // only the first `count` lanes of the first `row_count` rows are threads (both >= 1)
  bool whole_block = false;  // Block, Linear: the tile is the block, so barriers need no suspension. Block: rows run through y and z
  Dim3 block{0, 0, 0};       // constant block dimensions, 0 = unknown

  int width() const { return lanes * parts; }        // lanes of one row
  int threads() const { return width() * rows; }
  bool operator==(const TileConfig&) const = default;
};

// Arguments of a tile function: i32 tile(...). The result is 0 when all threads have finished, else the suspend point that they wait at, which is also the
// `state` to continue with. State 0 starts the threads.
enum TileArg : unsigned {
  kLaunchArg,   // const GwLaunch*
  kWorkerArg,   // WorkerCtx*, null in inline entries
  kParamsArg,   // packed parameters
  kSharedArg,   // shared memory of the block
  kContextArg,  // memory of this tile that survives suspension: spilled values and private arrays; null if context_bytes is 0
  kAuxArg,      // BlockHeader. Space::List: i32 ids[3][width]. Space::Grid: the cache of combine.h, if there is one
  kStateArg,
  kPosXArg, kPosYArg, kPosZArg,        // of lane 0, row 0. Grid: global id. Block: tid. Linear: x is the linear thread index
  kBlockXArg, kBlockYArg, kBlockZArg,  // ctaid; unused in Grid and List
  kCountArg, kRowCountArg,             // masked tiles: numbers of lanes and rows that are threads
  kTileArgs
};
llvm::FunctionType* tile_type(llvm::LLVMContext& ctx);

// Shared by all tiles of a block, at the start of the frame: contributions of the threads to the barrier they wait at, and the totals of the last one.
struct BlockHeader {
  uint32_t yes = 0, arrived = 0;            // this round
  uint32_t last_yes = 0, last_arrived = 0;  // the barrier that was released last
  uint32_t relative_block = 0;              // LogBlocks entries: index of the block in the call
  // Warp operations of one-thread tiles. A thread that goes on may give its next operand before the others have read this one: two copies.
  uint32_t members = 0, yes_bits = 0, next_yes_bits = 0;
  uint64_t given[32] = {}, next_given[32] = {};
};
inline constexpr uint64_t kShortHeader = 64, kFullHeader = 576;  // without and with the last two arrays
static_assert(offsetof(BlockHeader, given) <= kShortHeader && sizeof(BlockHeader) <= kFullHeader);

// Calls that prepare() leaves in a kernel in addition to the gw.* functions of base/kernel_ir.h.
enum class TileOp : uint8_t {
  None,
  Gid,       // gw.vec.gid.{x,y,z}: i32 (): global id
  Thread,    // gw.vec.thread: i32 (): linear thread index in the block
  Lane,      // gw.vec.lane: i32 (): number of the thread in its tile, row by row
  Private,   // gw.vec.private: ptr (): private memory of the tile
  All,       // gw.vec.all: i1 (i1): true for all active threads of the tile
  Clip,      // gw.vec.clip: void (i32 axis, i64 lo, i64 hi, ...): a thread does something only if its global id lies in one of the half-open intervals
  Rows,      // gw.vec.rows: void (i64 width): the global ids x and y are column and row of a linear index, see linear_index.h
  Strip,     // gw.vec.strip: void (): threads may be suspended here, to let others catch up (cache blocking)
  // Made by split_at_suspensions() and remove_barriers(); `index` is part of the name.
  State,       // gw.vec.state: i32 (): the state that the tile was called with
  Park,        // gw.vec.park.<k>: void (): the thread will continue at state k. It returns next
  Save,        // gw.vec.save.<slot>: void (T): keep a value in the context
  Restore,     // gw.vec.restore.<slot>: T ()
  Contribute,  // gw.vec.contribute: void (i1): the thread's part in a barrier reduction
  Total,       // gw.vec.total.{0: number of true, 1: number of threads}: i32 (): result of the reduction at the last barrier
  Count,       // gw.vec.count: i32 (i1): number of active threads of the tile for which the argument is true
  // Tiles of one thread, whose warp operations are suspend points. A thread leaves its operand, waits, and then looks at what the others have left.
  Yield,       // gw.vec.yield: void (): a loop that may wait for another thread has gone round often enough
  Give,        // gw.vec.give: void (i64, i1)
  Peer,        // gw.vec.peer: i64 (i32): what the thread in that lane gave
  Members,     // gw.vec.members: i32 (): lanes that execute the operation together
  Yes,         // gw.vec.yes: i32 (): lanes that gave true
  Same,        // gw.vec.same: i32 (i64): members that gave this value
};
struct TileOpInfo { TileOp op = TileOp::None; int axis = 0, index = 0; };
TileOpInfo tile_op(const llvm::Instruction& i);
// `index`: axis, state or slot. `type`: of the value that Save and Restore move.
llvm::Function* declare_tile_op(llvm::Module& m, TileOp op, int index = 0, llvm::Type* type = nullptr);

}  // namespace gw::vec
