// backend.h - what a code generator must provide. FROZEN CONTRACT. Implemented by vec (wfv, scalar), reform and tier0; used by jit.
//
// The engine asks every back end what it proposes for a kernel, compiles one proposal at once and others in the background, and lets the
// tuner race them on live launches. All variants of a kernel compiled for one contract compute the same bits (for order-independent programs without
// relaxations), so they are interchangeable at any chunk boundary.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/summary.h"
#include "base/abi.h"
#include "base/cpu.h"
#include "base/kernel_info.h"
#include "base/status.h"

namespace llvm { class Function; class LLVMContext; class Module; class TargetMachine; }

namespace gw::jit {

enum class BackendId : uint8_t { Interp = 0, Scalar = 1, Tier0 = 2, Wfv = 3, Reform = 4 };
const char* backend_name(BackendId);  // "interp", "scalar", "tier0", "wfv", "reform"

// Entries a caller can ask for. Blocks is always produced. The engine always asks for Box if the kernel has a free iteration space, so tile-by-tile fusion and
// time tiling work with the code at hand; box, threads and log_blocks have their conditions in base/abi.h.
// Inline may be emitted only if all of this holds, else the back end leaves it out: free_iteration_space(), no frame memory, no trap, assert, printf,
// malloc or other runtime call, no recursion. It obeys the rules in fastpath.h: own MXCSR, own guards, own cost check against CompileSpec::inline_budget.
enum EntryMask : uint32_t { kBlocks = 1, kBox = 2, kInline = 4 /* gwInlineEntry of fastpath.h */, kThreads = 8, kLogBlocks = 16 };

// The contract bits that change generated code. The others concern planner passes only and never lead to different variants.
inline constexpr uint32_t kCodeContract = GW_CONTRACT_REASSOC | GW_CONTRACT_APPROX_MATH | GW_CONTRACT_FTZ;

// The set of threads executed together: rows x (parts * lanes) threads.
struct Tile {
  uint8_t lanes = 16;                // threads per vector register: 4, 8, 16 (32 and 64 for narrow types)
  uint8_t parts = 2;                 // registers side by side along the vector axis
  uint8_t rows = 1;                  // register groups along the second axis (register blocking)
  uint8_t axis = 0;                  // vector axis: 0 x, 1 y, 2 z of tid (or of gid when the iteration space is free)
  uint8_t row_axis = 1;
  bool whole_block = false;          // the tile is the block: no suspension at barriers, thread ids are constants
  bool operator==(const Tile&) const = default;
};

// A condition on the launch that a specialised variant relies on. The engine checks it once per launch, before a Blocks, Box, Threads or LogBlocks entry
// runs. An Inline entry checks its own guards and declines. a, b are slots of KernelInfo: fields of structs and of __constant__ variables qualify too.
struct Guard {
  enum Kind : uint8_t {
    SlotEquals,                      // slot a, zero-extended, == value
    SlotInRange,                     // slot a, sign-extended from its size, in [value, value2]
    SlotAligned,                     // pointer slot a: address % value == 0
    NoAlias,                         // hulls of the accesses rooted at slots a and b are disjoint (or both only read)
    OrderFree,                       // ConcreteFootprint::order_free
    GridAtMost,                      // number of threads along axis a <= value
  } kind;
  uint16_t a = 0, b = 0;
  uint64_t value = 0, value2 = 0;
  bool operator==(const Guard&) const = default;
};

// One request to a back end. Also the variant part of the cache key (see key()).
struct CompileSpec {
  BackendId backend = BackendId::Wfv;
  Isa isa = Isa::Avx2;               // upper bound; the engine sets it from gw::isa()
  bool fp16 = false, bf16 = false;   // AVX512-FP16 / BF16 instructions allowed: gw::use_fp16(), use_bf16(). Independent of the tier
  uint32_t entries = kBlocks;
  uint32_t contract = 0;             // relaxations the code may exploit, a subset of kCodeContract. REASSOC: privatise floating-point atomics, reorder
                                     // reductions. APPROX_MATH: mathlib::declare_vector(..., approx). FTZ: MXCSR of inline entries. Fusing mul+add was
                                     // decided at lowering and is not here
  Tile tile;
  Dim3 block{0, 0, 0}, grid{0, 0, 0};  // nonzero components are constants the code may use. The engine runs the variant only for such launches
  std::vector<Guard> guards;         // facts the code may use
  uint32_t inline_budget = 0;        // Inline entry: decline when threads * KernelSummary::cost, computed from args, exceeds this many instructions
  bool nt = false;                   // streaming stores for full, aligned vector stores when the launch sets GW_LAUNCH_NT_STORES
  uint16_t prefetch_bytes = 0;       // software prefetch distance for strided reads
  uint16_t strip = 0;                // > 0: strip-mine uniform loops by this many iterations (cache blocking), with the state of all threads of the call saved
                                     // between strips: across the whole range given to the entry if free_iteration_space() && gid_only, else per block
  uint8_t loop_mode = 0;             // back-end specific strategy for varying loops: 0 default; reform: 1 masked, 2 refill, 3 orbit
  uint8_t effort = 2;                // 0 fastest compile .. 3 best code
  uint64_t key() const;              // stable hash of all fields
};

// What a caller must know about finished code. The same record in Emitted, in Variant and in the disk cache.
struct CodeTraits {
  std::vector<Guard> guards;         // subset of spec.guards that the code actually relies on, plus nothing else
  uint32_t used_contract = 0;        // subset of spec.contract that influences results: goes into gwLaunchReport
  uint32_t chunk[3] = {0, 0, 0};     // box of threads the code wants per call (cache blocking), 0 = any. The executor cuts launches into such boxes, rounded so
                                     // that calls do not share output cache lines, and calls the Box entry
  uint64_t max_threads_per_call = 0; // 0 = no limit. Never pass more threads (Box, Threads), nor more than one block above it (Blocks)
  uint32_t frame_fixed = 0, frame_per_block_thread = 0, frame_per_call_thread = 0;
  std::string notes;                 // one line for GW_LOG=2: "tile 4x2x16 y, 3 barriers, 12% masked"
  // WorkerCtx::frame must have this much for calls of at most `threads_per_call` threads.
  size_t frame_bytes(uint32_t threads_per_block, uint64_t threads_per_call) const {
    return frame_fixed + size_t(frame_per_block_thread) * threads_per_block + size_t(frame_per_call_thread) * threads_per_call;
  }
};

// What a back end produced for one spec. Exactly one of `module` and `native` is set.
struct Emitted {
  std::unique_ptr<llvm::Module> module;   // host IR, verified, unoptimised by LLVM's x86 pipeline; symbols below are its only external definitions
  struct Native { std::shared_ptr<void> owner; void *blocks = nullptr, *box = nullptr, *inlined = nullptr, *threads = nullptr, *log_blocks = nullptr; } native;
  std::string blocks, box, inlined, threads, log_blocks;  // symbol names; empty = entry not available (allowed for all but blocks)
  CodeTraits traits;
};

// Everything a back end may look at. `kernel` is canonical, lives in a private clone that the back end may modify or consume, and
// belongs to `ctx`, which no other thread uses during the call.
struct BackendInput {
  std::unique_ptr<llvm::Module> module;
  llvm::Function* kernel = nullptr;
  llvm::LLVMContext* ctx = nullptr;
  const KernelInfo* info = nullptr;
  const analysis::KernelSummary* summary = nullptr;
  llvm::TargetMachine* tm = nullptr;     // already restricted to spec.isa, fp16 and bf16
  std::string symbol_prefix;             // names of emitted functions start with this
  // Address of a module variable or a runtime function (abi.h) by the name it has in the IR, null if unknown. For back ends that emit machine code themselves;
  // IR keeps external symbols, and the JIT links them. Native code is not stored on disk, so it may contain addresses.
  std::function<void*(std::string_view)> resolve;
};

struct Proposal {
  CompileSpec spec;
  double cost = 1;                   // expected ns per thread, comparable between back ends
  double compile_us = 1000;          // expected compile time. The engine weighs it against cost for the variant the first launch has to wait for
};

class Backend {
 public:
  virtual ~Backend() = default;
  virtual BackendId id() const = 0;
  // Specs worth trying for launches of this shape, best first, at most 8. Empty = cannot handle the kernel. Must be cheap (< 100 us) and
  // must not look at IR: everything it needs is in the summary. `launch.params` and `globals` (storage of KernelInfo::globals) are valid. `contract`: what the
  // code may exploit; put it into the specs. A back end that reaches good code only slowly should also propose a quick version (effort 0 or 1) with its own
  // compile_us, so that kernels tier0 refuses still start fast.
  virtual std::vector<Proposal> propose(const KernelInfo&, const analysis::KernelSummary&, const GwLaunch& launch, std::span<const Range> globals,
                                        uint32_t entries, uint32_t contract) const = 0;
  // Thread-safe. GW_ERROR_NOT_SUPPORTED with a reason is an ordinary answer. Must finish: the engine abandons a compile that exceeds
  // its budget (5 s) and never asks for that spec again. LLVM fatal errors are caught by the caller (CrashRecoveryContext).
  virtual Expected<Emitted> emit(BackendInput in, const CompileSpec& spec) const = 0;
};

}  // namespace gw::jit
