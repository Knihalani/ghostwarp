// combine.h - device atomics whose result nobody uses, such as those of a histogram: a small cache per call collects updates, so that few of them need a locked
// instruction. Private to vec.
//
// The cache is direct-mapped by address. An entry holds an address and the combination of all operands for it since it was filled; it is written back by
// one atomic operation when another address needs its place, and at the end of the call. The results of relaxed atomics are promised only when the launch
// ends, or to a thread that looks at the memory itself: combinable() makes sure that none does.
#pragma once
#include <llvm/IR/Instructions.h>

#include <optional>

#include "vec/ir_util.h"

namespace gw::vec {

struct CombineOp {
  llvm::AtomicRMWInst::BinOp op;
  llvm::Type* type;
};
inline constexpr uint64_t kCombineEntries = 4096, kCombineHeader = 64;                  // entries of 16 bytes: address, operand. Header: index mask (i64)
inline constexpr uint64_t kCombineBytes = kCombineHeader + 16 * kCombineEntries;

// The result of an operation on memory, and the operand that changes nothing (null: there is none).
llvm::Value* apply_atomic(Builder& b, llvm::AtomicRMWInst::BinOp op, llvm::Value* old, llvm::Value* v);
llvm::Constant* neutral_operand(llvm::AtomicRMWInst::BinOp op, llvm::Type* t);

// All device atomics of the kernel can go through one cache: they are the same commutative operation on one type, their results are unused, and nothing that
// a thread does after one of them looks at memory that may be the same. `reassociate`: floating-point sums may be regrouped.
std::optional<CombineOp> combinable(const llvm::Function& f, bool reassociate);
bool goes_through_cache(const llvm::Instruction& i, const std::optional<CombineOp>& c);

// Adds `v` for the integer `address`. `cache` is the memory of kCombineBytes.
void combine_atomic(Builder& b, const CombineOp& c, llvm::Value* cache, llvm::Value* mask, llvm::Value* address, llvm::Value* v);
llvm::Value* load_combine_mask(Builder& b, llvm::Value* cache);
// Empties a cache with room for about `updates` (i64) operations; writes everything back.
void open_combine_cache(Builder& b, llvm::Value* cache, llvm::Value* updates);
void flush_combine_cache(Builder& b, const CombineOp& c, llvm::Value* cache);

}  // namespace gw::vec
