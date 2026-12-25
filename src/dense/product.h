// product.h - a checked matrix product, as gemm() hands it to one of the drivers.
#pragma once
#include <algorithm>
#include <optional>

#include "base/cpu.h"
#include "dense/chain.h"
#include "dense/operand.h"
#include "dense/output.h"
#include "runtime/pool.h"

namespace gw::dense {

struct Product {
  int64_t M = 0, N = 0, K = 0;
  Operand A, B;
  const PackedMatrix *pA = nullptr, *pB = nullptr;   // if set, A or B is not read
  Output out;
  Rounding rounding = Rounding::FMA;
  bool into_c = false;                               // sums start from beta * C instead of +0. Only the exact contract; out.alpha is 1
  Contract contract = Contract::EXACT;
};

// Slots that a call may use: one inside a region.
inline uint32_t usable_slots() { return rt::in_region() ? 1 : rt::num_slots(); }

// Every entry point holds the lead for the whole call, except inside a region, where scratch memory of the slot is the caller's anyway.
class CallScope {
 public:
  CallScope() { if (!rt::in_region()) lead_.emplace(); }
 private:
  std::optional<rt::Lead> lead_;
};

// Runs fn over the chunks on the pool, or on this thread if the whole region takes less than a fork and join.
inline bool run_chunks(int64_t chunks, double estimated_ns, rt::RegionFn fn, void* ctx) {
  if (chunks <= 0) return true;
  const bool alone = chunks == 1 || usable_slots() == 1 || estimated_ns < rt::parallel_threshold_ns();
  return (alone ? rt::run_inline(uint32_t(chunks), fn, ctx) : rt::parallel_for(uint32_t(chunks), 1, fn, ctx)) == rt::kNoFault;
}
constexpr int64_t kMaxChunks = 60000;

// The one tile configuration of the library (tiles.h), registered with the pool. Only if isa() == Isa::Amx.
uint32_t amx_configuration();

// Adds a finished block of fp32 sums (kBlockRow elements per row, used as workspace) to C, which gets its factor beta with the `first` one.
void deliver_block(const Output& out, float* block, int64_t i, int64_t j, int32_t m, int32_t n, bool first, bool last);

// The tasks of one region: blocks of rows times parts of the columns. All tasks of a block of rows are neighbours, so that a slot packs it once. There are enough of
// them for stealing to even out, and none is shorter than a few microseconds if that can be helped.
class TaskGrid {
 public:
  TaskGrid() = default;
  TaskGrid(int64_t m, int64_t n, int64_t mr, int64_t nr, int64_t mc, uint32_t slots, double estimated_ns, bool split_rows = true) : m_(m), n_(n) {
    const int64_t wanted = slots == 1 ? 1 : std::clamp<int64_t>(int64_t(estimated_ns / 4000), 1, 8 * int64_t(slots));
    row_block_ = round_up(split_rows ? mc : m, mr);
    if (split_rows && m < mc * slots && wanted > 1) row_block_ = std::min(row_block_, round_up(divide_up(m, slots), mr));
    const int64_t panels = divide_up(n, nr), parts = std::clamp<int64_t>(divide_up(wanted, divide_up(m, row_block_)), 1, panels);
    column_part_ = divide_up(panels, parts) * nr;
    column_parts_ = divide_up(n, column_part_);
  }
  int64_t count() const { return divide_up(m_, row_block_) * column_parts_; }
  struct Task { int64_t i, rows, j, columns; };
  Task operator[](int64_t index) const {
    const int64_t i = index / column_parts_ * row_block_, j = index % column_parts_ * column_part_;
    return {i, std::min(row_block_, m_ - i), j, std::min(column_part_, n_ - j)};
  }

 private:
  int64_t m_ = 0, n_ = 0, row_block_ = 1, column_part_ = 1, column_parts_ = 1;
};

// Memory that a driver takes from the caller's workspace, piece by piece. With base == nullptr it only adds up sizes.
class Carver {
 public:
  explicit Carver(void* base = nullptr) : base_(static_cast<char*>(base)) {}
  template <class T> T* take(int64_t n) {
    char* const p = base_ ? base_ + used_ : nullptr;
    used_ += size_t(round_up(n * int64_t(sizeof(T)), 64)) + kGap;
    return reinterpret_cast<T*>(p);
  }
  size_t used() const { return used_; }

 private:
  static constexpr size_t kGap = 256;                // kernels may read this much beyond packed data
  char* base_;
  size_t used_ = 0;
};

// ---- drivers ----------------------------------------------------------------------------------------------------------------

// gemm_chain.cpp: fp32 or fp64 multiply-adds.
size_t chain_workspace(const Product& p, Arithmetic arithmetic);
Status chain_product(const Product& p, Arithmetic arithmetic, void* workspace);
size_t chain_packed_bytes(bool is_a, int64_t rows, int64_t cols, Dtype type);
Status chain_pack(PackedMatrix* out, const Operand& x);
// block = the sum over steps k0 .. k0 + k of a block of at most 32 x 32 elements, kFmaSums, straight from the sources. scratch: kChainBlockScratch(k) bytes.
constexpr size_t chain_block_scratch(int64_t k) { return size_t(k) * 32 * 4 * 2 + 1024; }
void chain_block(const Product& p, int64_t i, int64_t j, int32_t m, int32_t n, int64_t k0, int64_t k, void* scratch, float* block);

// gemm_bf16.cpp: operands split into 1 to 3 bf16 parts.
size_t bf16_workspace(const Product& p, int parts);
Status bf16_product(const Product& p, int parts, void* workspace, Report* report);
size_t bf16_packed_bytes(bool is_a, int64_t rows, int64_t cols, int parts);
Status bf16_pack(PackedMatrix* out, const Operand& x, int parts);
Operand bf16_source(const PackedMatrix& m);            // the copy that blocks without tiles read

// gemm_digits.cpp: 24-bit fixed point in int8 digits. Only with AMX, and without packed operands.
size_t digits_workspace(const Product& p);
Status digits_product(const Product& p, void* workspace, Report* report);
Status digits_suit(const Product& p, bool* suit);      // looks at a part of the operands, which have at least 32 rows and columns

// gemm_int.cpp: integers. Operands are plain, alpha and beta integers.
size_t int_workspace(const Product& p);
Status int_product(const Product& p, void* workspace);

}  // namespace gw::dense
