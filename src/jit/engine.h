// engine.h - programs, kernels, compilation, code cache, tuner. FROZEN CONTRACT. Module: jit.
//
// Ownership: Engine (process singleton) -> Program (one gwModule) -> Kernel -> PlanClass, LaunchPlan, Variant. Raw pointers returned here are owned by that
// chain and stay valid until the Program is destroyed; the API layer drains the device before that.
// Threads: every function is thread-safe. Hits (plan() of a known shape, choose() of a settled class) take no lock.
// Compilation: a launch waits for code only if no variant of its (kernel, contract, block) exists at all, and then for the proposal with the least
// compile_us * 1000 + cost * threads / num_slots(), not for the best one. The best one (least cost) is queued at once if it is a different one. Everything else
// goes to the background thread as well: SCHED_OTHER at nice 10 for code that launches are waiting to use, SCHED_IDLE only for speculative tuner
// alternatives. (At SCHED_IDLE a 30 ms compile took 1.7 s while the pool was busy: measured.) While the queue is not empty it asks the pool to leave a CPU
// free (rt::set_background_threads). The compile thread never opens a parallel region.
// Fallback chain on failure: chosen back end -> other proposals -> scalar -> interpreter. Only if the interpreter refuses too does the caller see
// an error. With GW_STRICT=1 the first failure is returned.
#pragma once
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/summary.h"
#include "base/kernel_info.h"
#include "base/status.h"
#include "jit/backend.h"
#include "jit/plan.h"

namespace llvm { class Function; class LLVMContext; class Module; }

namespace gw::jit {

struct ProgramOptions { uint32_t contract = 0; bool eager = false; };  // contract: only GW_CONTRACT_FMA matters here

class Program;

class Kernel {
 public:
  const std::string& name() const;
  uint64_t id() const;               // process-unique, never reused
  uint64_t content_hash() const;     // hash of the canonical IR and lowering options: equal hash = same semantics, across processes
  Program& program() const;          // of a joint kernel: the program of its first part
  const KernelInfo& info() const;
  const analysis::KernelSummary& summary() const;
  // Storage of info().globals, in that order. Allocated or bound when the kernel gets its first plan; constant from then on.
  std::span<const Range> global_ranges() const;

  // The plan for a shape under a contract (the process's, the function's or the launch's; masked with kCodeContract here). Errors:
  // GW_ERROR_INVALID_CONFIGURATION (zero dimension, block over 1024 threads, .reqntid mismatch). Does not compile; the class's `best` may still be null.
  Expected<LaunchPlan*> plan(Dim3 grid, Dim3 block, uint32_t dynamic_shared, uint32_t contract);
  // Make sure that the class has a variant with all these entries that needs no guard, compiling synchronously if necessary. `launch` supplies slot values for
  // the proposals. GW_ERROR_NOT_SUPPORTED if no back end can provide an entry other than Blocks.
  Expected<const Variant*> ensure(LaunchPlan& p, const GwLaunch& launch, uint32_t entries = kBlocks);
  // Compile a particular spec now (planner passes, tests, GW_VARIANT). Cached by spec.key().
  Expected<const Variant*> variant(const CompileSpec& spec);
  // Same, in the background; `done` runs on the compile thread with null on failure. Duplicate requests are merged.
  void request(const CompileSpec& spec, std::function<void(const Variant*)> done = {});

  // The canonical IR. bitcode() is immutable and shared; parse it into a context of your own. with_ir() does that for you: fn gets a private or cached
  // read-only module, valid during the call. Neither takes a lock that a compile holds, so both may be called while the kernel is being compiled.
  std::shared_ptr<const std::string> bitcode() const;
  gwResult with_ir(const std::function<gwResult(const llvm::Function&)>& fn) const;

  // A new kernel made by transforming a private clone of this one's IR: launch-time specialisation, value-domain instantiation, backward slices.
  // `key` names the transformation and its parameters; the same key returns the same kernel. `xform` edits the module in place and updates info->params
  // (parameters may be added, removed or retyped); the result is canonicalised again. Derived kernels have their own summary, plans and variants, use the
  // program's module variables, and die with the program.
  Expected<Kernel*> derive(const std::string& key, const std::function<gwResult(llvm::Module&, llvm::Function&, KernelInfo*)>& xform);

  struct Impl;
  explicit Kernel(std::unique_ptr<Impl>);
  ~Kernel();

 private:
  std::unique_ptr<Impl> p_;
};

// Machine code that is not a kernel variant: fused launch loops, joint bodies, time-tiled drivers.
struct NativeCode {
  std::shared_ptr<void> owner;       // keeps the code mapped
  std::vector<void*> symbols;        // in the order requested
};

class Program {
 public:
  // image: PTX texts, one fat binary, or one device bitcode module (see gwModuleLoadData).
  static Expected<std::shared_ptr<Program>> load(std::span<const std::string_view> images, const ProgramOptions& opts);
  std::span<const std::string> kernel_names() const;
  Expected<Kernel*> kernel(std::string_view name);  // lowers, canonicalises and summarises on first use

  struct Global { void* address; uint64_t size; bool is_const; };
  // Storage of a module variable. On first use it is allocated in the arena and initialised, unless it was bound.
  Expected<Global> global(std::string_view name);
  // Use caller-owned storage. Writes the initial value (zeros if there is none) before it returns, exactly once: a value that the program copies there later is
  // never overwritten. Registers the storage with the arena as memory of kind `flags` (GW_MEM_DEVICE or GW_MEM_MANAGED), so launches that use the variable are
  // deferrable and versioned like any other; ~Program unregisters it. GW_ERROR_INVALID_VALUE once the variable has storage.
  gwResult bind_global(std::string_view name, void* storage, size_t size, uint32_t flags);

  struct Impl;
  explicit Program(std::unique_ptr<Impl>);
  ~Program();

 private:
  std::unique_ptr<Impl> p_;
};

class Engine {
 public:
  static Engine& get();

  // --- code made of several kernels: fused launches, launch loops, time-tiled drivers. `parts` are the kernels involved, possibly of different programs and
  // possibly the same one several times. The engine copies one kernel at a time, holding no lock of another, into one fresh module, and renames module variables so that
  // equal names of different programs stay apart and one variable used by two parts stays one symbol. What it returns dies when the first of the
  // programs involved is unloaded; passes are told through Pass::forget_kernel before that.

  // A new kernel whose body is built from the parts' bodies. xform gets them as internal functions f[i] with the canonical signature, whose
  // `contract` flags have been resolved to explicit fma calls or dropped, so that nothing is fused across parts. It adds the function named info->name and
  // fills in info->params; the result is canonicalised. Same key and parts, same kernel.
  Expected<Kernel*> derive_joint(std::span<Kernel* const> parts, const std::string& key,
                                 const std::function<gwResult(llvm::Module&, std::span<llvm::Function* const> f, KernelInfo* info)>& xform);
  // Vector IR of a variant of parts[which], for passes that build larger functions around it: `module` holds the entries named by the Emitted fields as
  // internal, always-inline functions with the signatures of abi.h. Link the modules of all parts together, then call compile() with the same `parts`.
  Expected<Emitted> emit_ir(std::span<Kernel* const> parts, uint32_t which, const CompileSpec& spec, llvm::LLVMContext& ctx);
  // Optimise and link host IR that uses module variables of `parts` (under the names that emit_ir gave them), runtime symbols and the math library.
  // `key` identifies the content for the caches; pass "" to bypass them.
  Expected<NativeCode> compile(std::unique_ptr<llvm::Module> m, std::unique_ptr<llvm::LLVMContext> ctx, std::span<Kernel* const> parts,
                               std::span<const std::string> symbols, const std::string& key);

  void submit_background(std::function<void()> job);  // runs on the compile thread, after jobs already queued
  void wait_idle();                                   // until the background queue is empty
  void close();                                       // for the end of the process: drops what has not started, after a short wait
  void register_backend(std::unique_ptr<Backend>);    // at start-up only; replaces a back end with the same id (tests)

  struct Counters { uint64_t compiles, cache_hits, disk_hits, fallbacks, failures; double compile_ms; };
  Counters counters() const;

 private:
  Engine();
  struct Impl;
  std::unique_ptr<Impl> p_;
};

// Chooses variants on live launches; every chunk is useful work. The executor calls choose() once per launch, just before running it, then pick() and
// report() around each chunk.
class Tuner {
 public:
  static Tuner& get();
  // Compiles if there is nothing to run yet (Kernel::ensure). Order of preference: the first admissible entry of cls->special (the last decision is remembered
  // by the values of the slots that guards look at), else cls->best, plus the other racing variants while the class is racing. Every variant returned is
  // admissible and has all `entries`. Settled, without specials: one load. fp may be null. Records the slot values: after 8 launches or 20 ms of run time with
  // equal constants, shapes or no-alias facts a guarded variant is requested in the background.
  Expected<Choice> choose(LaunchPlan& p, const GwLaunch& launch, const analysis::ConcreteFootprint* fp, uint32_t entries = kBlocks);
  // The variant for the next chunk on this slot. c.v[0] unless racing.
  const Variant* pick(const Choice& c, LaunchPlan& p, uint32_t slot) { return c.n == 1 ? c.v[0] : pick_racing(c, p, slot); }
  // Work done and time spent. Chunks shorter than 2 us, preempted (steal > 0) or on a faulted launch must not be reported.
  void report(LaunchPlan& p, const Variant* v, uint64_t threads, uint64_t ns);
  // Winners persist next to the code cache, keyed by kernel content, plan class and CPU model.
  void flush();

 private:
  const Variant* pick_racing(const Choice& c, LaunchPlan& p, uint32_t slot);
};

}  // namespace gw::jit
