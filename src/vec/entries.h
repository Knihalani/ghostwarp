// entries.h - the loops around the tiles: the entry points of base/abi.h and of fastpath.h. Private to vec.
#pragma once
#include <string>

#include "jit/backend.h"
#include "vec/combine.h"
#include "vec/prepare.h"
#include "vec/suspend.h"
#include "vec/tile.h"

namespace gw::vec {

// One kernel vectorised for one tile shape.
struct TileSet {
  llvm::Function* full = nullptr;    // all threads of the tile are active. May be null: then `masked` runs them too
  llvm::Function* masked = nullptr;  // never null, except for whole-block tiles that `full` covers
  TileConfig config;                 // `masked` is not looked at
  SuspendPlan suspend;
  std::optional<CombineOp> combine;  // the tiles expect a cache for atomics, see combine.h
  uint64_t context_bytes = 0;        // private arrays and saved values of one tile, multiple of 64
};

class EntryBuilder {
 public:
  EntryBuilder(llvm::Module& m, const PreparedKernel& kernel, const KernelInfo& info, const jit::CompileSpec& spec, std::string prefix, PassRunner& passes);

  // Free iteration spaces, Space::Grid.
  llvm::Function* box(const TileSet& tiles);
  llvm::Function* blocks_of_boxes(llvm::Function* box);
  // Null if the cost of a launch cannot be computed from its parameters.
  llvm::Function* inlined(const TileSet& tiles, const analysis::KernelSummary& summary);
  // Space::List.
  llvm::Function* threads(const TileSet& tiles);

  // Block after block: Space::Block and Space::Linear.
  llvm::Function* blocks(const TileSet& tiles, bool log);
  // What the frame has to hold for blocks(). The first number is all of it if the size of the block is known.
  static void frame_size(const TileSet& tiles, uint32_t* fixed, uint32_t* per_block_thread);
  // The same for a box() whose tiles take turns, per thread of the call.
  static uint32_t strip_frame_per_thread(const TileSet& tiles);

 private:
  struct Loop { llvm::Value *lo, *hi; };
  struct Frame { llvm::Value *header, *states, *contexts; };
  struct Block { llvm::Value *shared, *index[3], *relative; Frame frame; };

  llvm::Function* start(const char* what, llvm::Type* result, llvm::ArrayRef<llvm::Type*> args);
  llvm::Value* field(llvm::Value* base, uint64_t offset, llvm::Type* type, const char* name);
  llvm::CallInst* tile(llvm::Function* f, llvm::Value* context, llvm::Value* aux, llvm::Value* state, llvm::ArrayRef<llvm::Value*> pos,
                       llvm::ArrayRef<llvm::Value*> block, llvm::Value* shared, llvm::Value* count, llvm::Value* rows);
  void segments(int axis, Loop range, llvm::function_ref<void(Loop)> body);
  // Calls `body` for the part of the box that the kernel wants: all of it, or one box of columns and rows after the other for split_linear_index().
  void pieces(Loop range[3], llvm::function_ref<void(Loop[3])> body);
  // Calls `body` for each tile of a box. `rows` threads of the row axis and `count` lanes are inside; if `full`, all are.
  using GridBody = llvm::function_ref<void(llvm::ArrayRef<llvm::Value*> pos, llvm::Value* count, llvm::Value* rows, bool full)>;
  void grid_loops(const TileSet& tiles, Loop range[3], GridBody body);
  void strips(const TileSet& tiles, Loop range[3]);
  void turns(const TileSet& tiles, Loop range[3]);
  // Calls `body` for each tile of a block with its number, position, and number of lanes and rows (null: full).
  using TileBody = llvm::function_ref<void(llvm::Value* number, llvm::ArrayRef<llvm::Value*> pos, llvm::Value* count, llvm::Value* rows)>;
  void block_loops(const TileSet& tiles, TileBody body);
  // Runs the tiles that `each` enumerates from one suspend point to the next. `each` calls its argument with the number, position, count and rows of a tile, and
  // whether it is known to be full.
  using RoundBody = llvm::function_ref<void(llvm::Value* number, llvm::ArrayRef<llvm::Value*> pos, llvm::Value* count, llvm::Value* rows, bool full)>;
  void rounds(const TileSet& tiles, const Block& block, llvm::function_ref<void(RoundBody)> each);
  void run_block(const TileSet& tiles, const Block& block);
  void open_barrier(const Block& block);
  void run_single_threads(const TileSet& tiles, const Block& block);
  llvm::Function* specialise(llvm::Function* f, int state);
  llvm::Value* tile_count(const TileSet& tiles);
  llvm::Value* block_size(int axis);
  void fail();

  llvm::Module& m_;
  const PreparedKernel& kernel_;
  const KernelInfo& info_;
  const jit::CompileSpec& spec_;
  std::string prefix_;
  PassRunner& passes_;
  Builder b_;
  llvm::Type *i32_, *i64_, *ptr_;
  llvm::Value *launch_ = nullptr, *worker_ = nullptr, *params_ = nullptr;
};

}  // namespace gw::vec
