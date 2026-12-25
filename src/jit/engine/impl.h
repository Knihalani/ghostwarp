// impl.h - the state behind engine.h. Private to module jit.
//
// Locks, outermost first; none is held while code is compiled, while a callback of another module runs, or while storage is allocated:
//   KernelTable (kernels of a program, derived kernels, joint kernels) -> Race::m (tuning state of a class) -> Kernel::Impl::m (classes, plans, variants)
#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "jit/engine.h"
#include "jit/engine/background.h"
#include "jit/engine/compiler.h"
#include "jit/engine/disk_cache.h"
#include "ptx/frontend.h"

namespace gw::jit {

// --- kernels as data

// Everything a compile needs to know about a kernel. Immutable and shared: a compile that was abandoned may outlive the kernel.
struct KernelData {
  KernelInfo info;
  analysis::KernelSummary summary;
  std::string bitcode;               // canonical IR without value names
  uint64_t content_hash = 0;
};
// Canonicalises, summarises and packs the kernel info->name of m. Run it through contained() or run_guarded().
Expected<std::shared_ptr<const KernelData>> make_kernel_data(llvm::Module& m, KernelInfo info);
// Parses the bitcode into ctx.
Expected<std::unique_ptr<llvm::Module>> parse_kernel(const KernelData& k, llvm::LLVMContext& ctx);
// For the disk cache.
std::string encode_kernel(const KernelData& k);
std::shared_ptr<const KernelData> decode_kernel(std::string_view text);  // null if malformed

// What a program is made from: linked PTX, device bitcode, or (in tests) LLVM IR.
class Frontend {
 public:
  virtual ~Frontend() = default;
  virtual std::span<const std::string> kernels() const = 0;
  virtual std::span<const ptx::GlobalVar> globals() const = 0;
  virtual Expected<ptx::Lowered> lower(std::string_view kernel, llvm::LLVMContext& ctx, const ptx::LowerOptions& options) const = 0;
  virtual uint64_t hash() const = 0;
  virtual uint64_t function_token(std::string_view) const { return 0; }
  virtual const ptx::Source* source() const { return nullptr; }  // for the interpreter
};
Expected<std::shared_ptr<const Frontend>> make_frontend(std::span<const std::string_view> images);

// Kernels made at most once per key, outside the lock; whoever asks for the same one meanwhile waits. Failures are remembered as well.
class KernelTable {
 public:
  Expected<Kernel*> get(const std::string& key, const std::function<Expected<std::unique_ptr<Kernel>>()>& make);
  // Removes and destroys the kernels for which `which` holds.
  void remove(const std::function<bool(Kernel&)>& which);
  void for_each(const std::function<void(Kernel&)>& fn);

 private:
  struct Entry { bool ready = false; std::unique_ptr<Kernel> kernel; Error error; };
  std::mutex m_;
  std::condition_variable ready_;
  std::map<std::string, std::shared_ptr<Entry>> entries_;
};

// --- programs

struct Program::Impl {
  Program* self = nullptr;
  std::shared_ptr<const Frontend> front;
  ProgramOptions options;
  KernelTable kernels;

  struct Storage { void* address = nullptr; uint64_t size = 0; uint32_t flags = 0; bool bound = false; };
  std::mutex storage_mutex;
  std::map<std::string, Storage, std::less<>> storage;
  std::unordered_map<std::string_view, const ptx::GlobalVar*> variables;  // by name, into front->globals()

  static Impl& of(const Program& p) { return *p.p_; }
  const ptx::GlobalVar* find(std::string_view name) const;
  // Storage of a variable and of all variables that initial values refer to. storage_mutex is held.
  Expected<Storage> allocate(const ptx::GlobalVar& v);
  void initialise(const ptx::GlobalVar& v, void* memory) const;  // contents; all addresses in it are known
  Expected<std::shared_ptr<const KernelData>> lower(const std::string& kernel) const;
};
// A module variable as seen from a kernel's IR. Joint kernels use variables of several programs, under other names.
struct Variable { Program::Impl* program = nullptr; std::string name; };
using VariableMap = std::map<std::string, Variable, std::less<>>;
Expected<std::shared_ptr<Program>> make_program(std::shared_ptr<const Frontend> front, const ProgramOptions& options);

// --- plans and variants

// Measurements of one variant within one race.
struct Arm {
  const Variant* variant = nullptr;
  double expected_ns = 0;            // per thread, from the back end's proposal
  std::atomic<uint64_t> threads{0}, ns{0};
  std::atomic<uint32_t> chunks{0};
  std::atomic<double> sum{0}, squares{0};  // of the times per thread of single chunks
  std::atomic<bool> out{false};
  double rate() const { const uint64_t t = threads.load(std::memory_order_relaxed); return t ? double(ns.load(std::memory_order_relaxed)) / double(t) : 0; }
  void clear() { threads = 0; ns = 0; chunks = 0; sum = 0; squares = 0; out = false; }
};

struct ClassState;

// What the tuner knows about one class. See tuner.cpp.
struct Race {
  std::mutex m;                      // for everything that is not atomic
  Arm arms[Choice::kMax];            // variants without conditions; arms[0..n)
  std::atomic<uint32_t> n{0};
  std::atomic<uint32_t> turn[64] = {};  // per slot: which arm is next

  // A special variant on trial runs side by side with what would run without it, in launches that admit both.
  struct Trial { Arm special, rival; };
  std::atomic<Trial*> trial{nullptr};
  std::vector<std::unique_ptr<Trial>> trials;  // all there ever were, so that readers need no lock
  uint32_t launches_since_change = 0;

  // What stayed the same in the last launches.
  std::vector<uint64_t> last_slots;
  std::vector<uint32_t> same_for;    // launches in a row with that value
  std::vector<std::pair<uint16_t, uint16_t>> pairs;  // pointer slots that might alias in a way that matters
  uint64_t disjoint = 0;             // bit i: pairs[i] never overlapped so far
  uint32_t with_footprint = 0;       // launches in a row for which the caller knew the footprint
  bool order_free = false;
  Dim3 last_grid{0, 0, 0};
  uint32_t same_grid = 0;
  uint32_t observed = 0;             // launches seen by observe()
  uint32_t served = 0;               // launches that a special variant ran; observe() does not see them
  uint32_t unsettled = 0;            // launches since the last forced decision
  std::atomic<uint64_t> run_ns{0};
  uint32_t requested = 0;            // special variants asked for
  std::atomic<bool> pending{false};  // one is being compiled
  std::atomic<bool> respecialise{false};  // the best general variant has changed: its special versions may be better than the ones in use
  bool alternatives_requested = false, dirty = false;

  // Launches whose cost the summary does not know: time per thread by (grid, values of the slots that decide loop exits).
  struct Known { std::atomic<uint64_t> key{0}; std::atomic<float> ns_per_thread{0}; };
  Known known[256];
  std::atomic<uint64_t> current{0};       // key of the launch that choose() saw last
  std::atomic<float> units_per_thread{0}; // its cost per thread, 0 if unknown
};

struct ClassState : PlanClass {
  Dim3 block;
  uint32_t dynamic_shared = 0, contract = 0;
  uint8_t log2_grid[3] = {};
  ClassState* next = nullptr;        // all classes of the kernel, newest first
  std::atomic<LaunchPlan*> any{nullptr};
  std::vector<LaunchPlan*> plans;    // under Kernel::Impl::m
  std::mutex ensure_mutex;           // one thread at a time decides what to compile first
  std::vector<std::unique_ptr<SpecialList>> lists;  // every list ever published. Under Race::m
  std::vector<Proposal> proposals;   // general ones, cheapest to run first. Under Race::m
  Race race_state;
  uint64_t key = 0;                  // of the shape, stable between processes
  bool cost_known = false;           // KernelSummary::cost has no unknown part
};
// Null if the plan was not made by this module (tests build their own).
inline ClassState* state_of(const LaunchPlan& p) { return p.kernel ? static_cast<ClassState*>(p.cls) : nullptr; }

// Open addressing, insert-only. Readers take no lock; writers hold Kernel::Impl::m. Outgrown tables are kept for readers that still look at them.
template <class T> class LockFreeTable {
 public:
  template <class Match> T* find(uint64_t hash, Match match) const {
    const Table* t = table_.load(std::memory_order_acquire);
    if (!t) return nullptr;
    for (uint64_t i = hash & t->mask;; i = (i + 1) & t->mask) {
      const Cell& c = t->cells[i];
      T* v = c.value.load(std::memory_order_acquire);
      if (!v) return nullptr;
      if (c.hash.load(std::memory_order_relaxed) == hash && match(*v)) return v;
    }
  }
  void insert(uint64_t hash, T* v) {
    Table* t = tables_.empty() ? nullptr : tables_.back().get();
    if (!t || 2 * (used_ + 1) > t->mask + 1) t = grow(t);
    put(*t, hash, v);
    used_++;
  }

 private:
  struct Cell { std::atomic<uint64_t> hash{0}; std::atomic<T*> value{nullptr}; };
  struct Table { uint64_t mask; std::unique_ptr<Cell[]> cells; };
  static void put(Table& t, uint64_t hash, T* v) {
    uint64_t i = hash & t.mask;
    while (t.cells[i].value.load(std::memory_order_relaxed)) i = (i + 1) & t.mask;
    t.cells[i].hash.store(hash, std::memory_order_relaxed);
    t.cells[i].value.store(v, std::memory_order_release);
  }
  Table* grow(const Table* old) {
    const uint64_t size = old ? 2 * (old->mask + 1) : 16;
    auto t = std::make_unique<Table>(Table{size - 1, std::make_unique<Cell[]>(size)});
    if (old) {
      for (uint64_t i = 0; i <= old->mask; i++) {
        if (T* v = old->cells[i].value.load(std::memory_order_relaxed)) put(*t, old->cells[i].hash.load(std::memory_order_relaxed), v);
      }
    }
    tables_.push_back(std::move(t));
    table_.store(tables_.back().get(), std::memory_order_release);
    return tables_.back().get();
  }
  std::atomic<const Table*> table_{nullptr};
  std::vector<std::unique_ptr<Table>> tables_;
  uint64_t used_ = 0;
};

struct Kernel::Impl {
  Kernel* self = nullptr;
  Program::Impl* program = nullptr;
  std::vector<Program::Impl*> programs;  // of a joint kernel: all involved
  uint64_t id = 0;
  std::shared_ptr<const KernelData> data;
  VariableMap variables;             // every name in info.globals
  KernelTable derived;
  bool interpretable = false;        // the program has its PTX: not a derived kernel

  std::mutex storage_mutex;
  std::atomic<bool> has_storage{false};
  std::vector<Range> ranges;         // constant once has_storage

  std::mutex m;
  LockFreeTable<LaunchPlan> plans;
  LockFreeTable<ClassState> classes;
  std::atomic<ClassState*> all_classes{nullptr};
  std::vector<std::unique_ptr<LaunchPlan>> owned_plans;
  std::vector<std::unique_ptr<ClassState>> owned_classes;

  // Every spec that was ever asked for, by key.
  struct Build {
    enum State { Waiting, Running, Ready, Failed } state = Waiting;
    std::unique_ptr<Variant> variant;
    std::shared_ptr<void> code;
    Error error;
    std::vector<std::function<void(const Variant*)>> done;  // of request()
  };
  std::unordered_map<uint64_t, std::shared_ptr<Build>> builds;
  std::condition_variable built;
  uint32_t next_variant = 0;

  static Impl& of(const Kernel& k) { return *k.p_; }
  ~Impl();
  gwResult allocate_variables();
  std::map<std::string, void*, std::less<>> addresses() const;  // of the module variables, by name in the IR. After allocate_variables()
  // Fills in what the engine decides: instruction set, entries that are always asked for, budget of inline entries.
  CompileSpec complete(CompileSpec spec, uint32_t entries) const;
  Expected<const Variant*> build(const CompileSpec& spec);  // compile, or wait for whoever does
  void build_later(const CompileSpec& spec, Urgency urgency, std::function<void(const Variant*)> done);
  // What the back ends propose for this launch: general proposals only, unless `special`.
  std::vector<Proposal> propose(const GwLaunch& launch, uint32_t entries, uint32_t contract, Dim3 block) const;
  void publish_best(ClassState& c, const Variant* v);
  const Variant* borrow(const ClassState& c, uint32_t entries);
  uint32_t standard_entries() const;
};
std::unique_ptr<Kernel> make_kernel(Program::Impl& program, std::vector<Program::Impl*> programs, std::shared_ptr<const KernelData> data, VariableMap variables);

// No condition on the launch beyond the shape of its class.
bool is_general(const Variant& v);
bool is_general(const CompileSpec& s);

// --- the engine

struct EngineState {
  EngineState();
  BackgroundQueue queue;
  DiskCache disk;
  std::array<std::atomic<const Backend*>, 5> backends{};  // by BackendId. Never destroyed: abandoned compiles may still use one that was replaced
  KernelTable joint;
  std::atomic<uint64_t> compiles{0}, cache_hits{0}, disk_hits{0}, fallbacks{0}, failures{0}, compile_ns{0};
};
EngineState& engine();               // never destroyed

std::unique_ptr<Backend> make_interp_backend();

// Compiles or loads code for one spec. No lock is held. `variables`: addresses by name in the IR.
struct BuiltCode { std::shared_ptr<void> owner; Variant variant; };
Expected<BuiltCode> build_code(std::shared_ptr<const KernelData> k, const CompileSpec& spec, std::map<std::string, void*, std::less<>> variables);
bool on_disk(const KernelData& k, const CompileSpec& spec);

// --- hooks between kernel.cpp and tuner.cpp

// A variant without conditions has been compiled for this class.
void variant_arrived(ClassState& c, const Variant* v, double expected_ns);
// The decision of an earlier process for this class, if any: puts it in front of `proposals` and asks for its special variants.
void recall_winner(Kernel::Impl& k, ClassState& c, std::vector<Proposal>* proposals);

void save_winners(Kernel::Impl& k);
// No access through slot a can touch what an access through slot b touches, unless both only read. The footprint is known.
bool hulls_disjoint(const analysis::ConcreteFootprint& fp, int32_t a, int32_t b);

}  // namespace gw::jit
