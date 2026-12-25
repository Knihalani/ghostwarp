// emitter.h - writes a tile function for a prepared kernel. Private to vec; see vectorize.h for the interface.
//
// Every value of the kernel has one of two representations: a scalar (per row, if rows differ), which is the value of lane 0 of a uniform or strided value, or
// rows x parts vectors of `lanes` elements. Vectors of uniform and strided values are made where they are used. Values that flow into phis, and masks, go through
// stack slots that SROA removes; so the emitter never has to place phis.
#pragma once
#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/SmallVector.h>

#include <map>
#include <memory>
#include <vector>

#include "vec/plan.h"
#include "vec/shape.h"
#include "vec/vectorize.h"

namespace gw::vec {

// The threads that execute a block: all of the tile, or rows x parts vectors of i1.
struct Mask {
  bool all = true;
  llvm::SmallVector<llvm::Value*, 8> v;
};

class Emitter {
 public:
  Emitter(llvm::Function& f, const TileConfig& config, const SuspendPlan& suspend, ShapeAnalysis& shapes, Plan& plan, const EmitOptions& options);
  llvm::Function* run(const std::string& name);

 private:
  using Values = llvm::SmallVector<llvm::Value*, 8>;
  struct Rep { Values scalar, vec; };

  // ---- control flow and masks (emitter.cpp)
  void find_slots();
  void decide_guards();
  bool needs_guard(const llvm::BasicBlock& bb) const;
  void entry();
  void emit_level(Level& level);
  void emit_block(llvm::BasicBlock* bb);
  void terminator(llvm::BasicBlock* bb);
  void edge(llvm::BasicBlock* from, llvm::BasicBlock* to, const Mask& mask);
  void jump(Level& level, llvm::ArrayRef<int> pending, llvm::ArrayRef<llvm::BasicBlock*> to);
  llvm::BasicBlock* begin_of(Level& level, int item);
  llvm::BasicBlock* new_block(const llvm::Twine& name);

  Mask mask_of(llvm::BasicBlock* bb);
  Mask mask_of(Level& level);
  llvm::ArrayRef<llvm::AllocaInst*> live_slots(const Level& level);  // threads of the current iteration of a divergent loop
  Mask load_mask(llvm::ArrayRef<llvm::AllocaInst*> slots);
  void store_mask(llvm::ArrayRef<llvm::AllocaInst*> slots, const Mask& m, bool accumulate);
  Mask both(const Mask& m, llvm::Value* cond, bool negate);
  llvm::SmallVector<llvm::AllocaInst*, 8> mask_slots(const llvm::Twine& name);
  llvm::Value* any(const Mask& m);
  llvm::Value* any_in_row(const Mask& m, int row);
  llvm::Value* part_mask(const Mask& m, int row, int part);        // never null
  llvm::Value* bits(const Mask& m, int row, int part);             // integer of `lanes` bits
  llvm::Value* bits_of(llvm::Value* mask_vector);

  // ---- values (emitter.cpp)
  llvm::Type* wide(llvm::Type* t) const { return llvm::FixedVectorType::get(t, lanes_); }
  int rows_of(const llvm::Value* v) const { return shapes_.of(v).rows ? rows_ : 1; }
  llvm::Value* scalar(llvm::Value* v, int row);                    // lane 0. Not for varying values
  llvm::Value* vec(llvm::Value* v, int row, int part);
  llvm::Value* element(llvm::Value* v, int row, int part, llvm::Value* lane);
  void set_scalar(const llvm::Instruction& i, llvm::function_ref<llvm::Value*(int row)> make);
  void set_vec(const llvm::Instruction& i, llvm::function_ref<llvm::Value*(int row, int part)> make);
  llvm::Value* lane_numbers(llvm::Type* t, int part, int64_t stride);

  // Runs `body` for each active thread in ascending order, with its own elements of `operands`. The body fills in one scalar for each type in `results`; they come
  // back as vectors, or as scalars for a tile of one thread.
  using ThreadBody = llvm::function_ref<void(llvm::ArrayRef<llvm::Value*> operand, llvm::MutableArrayRef<llvm::Value*> result)>;
  std::vector<Rep> for_each_thread(const Mask& m, llvm::ArrayRef<llvm::Value*> operands, llvm::ArrayRef<llvm::Type*> results, ThreadBody body);

  // ---- instructions
  void instruction(llvm::Instruction& i, const Mask& m);           // emit_ops.cpp
  llvm::Value* clone_scalar(llvm::Instruction& i, int row);
  llvm::Value* vector_op(llvm::Instruction& i, int row, int part);
  llvm::Value* divide(llvm::Instruction& i, const Mask& m, int row, int part);
  llvm::Value* divide_scalar(llvm::Instruction& i, int row);
  llvm::Value* extend_strided(llvm::Instruction& i, int row);
  void vector_intrinsic(llvm::CallInst& c);
  void math(llvm::CallInst& c, const Mask& m);
  void runtime_call(llvm::CallInst& c, const Mask& m);
  void call(llvm::CallInst& c, const Mask& m);
  void tile_operation(llvm::CallInst& c, TileOpInfo op, const Mask& m);
  void exchange(llvm::CallInst& c, TileOpInfo op);
  void trap(const Mask& m);
  void position(const llvm::CallInst& c);                          // emit_position.cpp
  llvm::Value* dimension(int axis);                                // block size
  llvm::Value* own_thread();                                       // linear index in the block, i64. Tiles of one thread
  llvm::Value* linear_thread(int row, llvm::Value* lane);          // in the launch, for diagnostics

  void load(llvm::LoadInst& l, const Mask& m);                     // emit_memory.cpp
  void store(llvm::StoreInst& s, const Mask& m);
  void stream(llvm::StoreInst& s);                                 // non-temporal stores
  void log_store(llvm::StoreInst& s, const Mask& m);
  void atomic(llvm::Instruction& i, const Mask& m);
  bool combined_atomic(llvm::AtomicRMWInst& a, const Mask& m);
  bool counted_atomic(llvm::AtomicRMWInst& a, const Mask& m);
  llvm::Value* one_atomic(llvm::Instruction& i, llvm::ArrayRef<llvm::Value*> operands);
  llvm::Value* only_if(llvm::Value* cond, llvm::Value* address);   // the address, or that of a dummy
  llvm::Value* last_active(const Mask& m, llvm::Value* v);         // the value of the highest active thread
  llvm::Value* last_active(const Mask& m, llvm::Value* v, int row, int end);  // the same among the rows [row, end)
  bool is_global(const llvm::Value* address) const;
  llvm::Value* any_row(const Mask& m, int part);                   // threads of any row
  llvm::Value* one_by_one(llvm::Value* address, llvm::Value* who, int row, int part);
  llvm::Value* scattered(llvm::Value* address, int row, int part);  // a vector of addresses for gathers and scatters

  // Accesses to fields of an array of structures of 2 to 4 elements that are performed together (emit_fields.cpp).
  struct FieldGroup {
    bool is_load = true;
    int fields = 0;                                                // elements per structure
    int64_t first = 0;                                             // bytes from the address of the member that performs the accesses to the first field in use
    llvm::SmallVector<llvm::Instruction*, 4> member;
    llvm::SmallVector<int, 4> field;                               // of each member, counted from the first in use
  };
  struct FieldLayout { int width, count; };
  void find_fields(llvm::BasicBlock& bb);
  void load_fields(const FieldGroup& g, const Mask& m);
  void store_fields(const FieldGroup& g, const Mask& m);
  FieldLayout layout_of(const FieldGroup& g) const;
  llvm::Value* field_mask(const FieldGroup& g, FieldLayout l, int n, llvm::Value* who);
  int register_bytes() const { return options_.avx512 ? 64 : 32; }

  void warp(llvm::CallInst& c, ir::IntrInfo what, const Mask& m);  // emit_warp.cpp
  llvm::Value* warp_bits(const Mask& m, llvm::Value* v, int row);  // i32: active threads of the warp for which v (null: true) holds
  llvm::Value* warp_vector(llvm::Value* v, int row);               // <32 x T>
  void set_from_warp(const llvm::CallInst& c, unsigned field, int row, llvm::Value* v);
  llvm::Value* reduce(ir::IntrInfo what, llvm::Value* v);

  llvm::Function& f_;
  const TileConfig t_;
  const int lanes_, parts_, rows_;
  const SuspendPlan& suspend_;
  ShapeAnalysis& shapes_;
  Plan& plan_;
  const EmitOptions& options_;
  llvm::Module& m_;
  const llvm::DataLayout& dl_;
  Builder b_;
  llvm::Function* out_ = nullptr;

  llvm::DenseMap<const llvm::Value*, Rep> rep_;
  std::map<std::pair<const llvm::Value*, unsigned>, Rep> field_;   // results that are aggregates
  llvm::DenseMap<const llvm::Instruction*, std::shared_ptr<FieldGroup>> fields_;
  std::map<std::tuple<llvm::BasicBlock*, const llvm::Value*, int, int>, llvm::Value*> made_;  // vectors of uniform and strided values
  llvm::DenseMap<const llvm::PHINode*, llvm::SmallVector<llvm::AllocaInst*, 8>> phi_slot_;

  Mask root_;
  llvm::DenseMap<const llvm::BasicBlock*, llvm::BasicBlock*> leader_;                    // null: the mask of the level
  llvm::DenseMap<const llvm::BasicBlock*, llvm::SmallVector<llvm::AllocaInst*, 8>> mask_slot_;  // of leaders
  llvm::DenseMap<const llvm::BasicBlock*, llvm::SmallVector<llvm::BasicBlock*, 4>> reset_at_;   // block -> blocks whose slots start afresh there
  llvm::DenseSet<const llvm::BasicBlock*> guarded_;                                      // leaders
  llvm::DenseMap<const Level*, llvm::SmallVector<llvm::AllocaInst*, 8>> live_;           // divergent loops: threads of the current iteration
  llvm::DenseMap<const Level*, llvm::BasicBlock*> exit_;                                 // divergent loops: where all threads have left
  llvm::DenseMap<const llvm::BasicBlock*, llvm::BasicBlock*> begin_;
  std::map<std::pair<llvm::BasicBlock*, const void*>, Mask> loaded_;
  llvm::AllocaInst *result_ = nullptr, *dummy_ = nullptr;
};

}  // namespace gw::vec
