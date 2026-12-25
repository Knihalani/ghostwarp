// kernel.cpp - plans, classes, variants and derived kernels.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <bit>

#include "base/env.h"
#include "jit/engine/contain.h"
#include "jit/engine/impl.h"
#include "runtime/pool.h"

namespace gw::jit {

namespace {

// An inline entry declines launches that are cheaper on several cores. Forking and joining costs about half a microsecond (runtime/pool.h) and saves 3/4 of the
// work on four cores, so the limit is near 1 us of one core, which executes roughly 30 scalar instructions of vectorised code per ns.
constexpr uint32_t kInlineBudget = 32768;
constexpr uint32_t kMaxPlansPerClass = 4096;
constexpr double kDiskLoadUs = 300;  // instead of the compile time, if the code is on disk

uint64_t shape_hash(Dim3 grid, Dim3 block, uint32_t dynamic_shared, uint32_t contract) {
  uint64_t h = hash_combine(uint64_t(grid.y) << 32 | grid.x, uint64_t(block.y) << 32 | block.x);
  h = hash_combine(h, uint64_t(grid.z) << 32 | block.z);
  return hash_combine(h, uint64_t(dynamic_shared) << 32 | contract);
}
uint8_t extent_class(uint32_t n) { return n == 1 ? 255 : uint8_t(std::bit_width(n)); }

std::string shape_text(Dim3 d) { return std::to_string(d.x) + "x" + std::to_string(d.y) + "x" + std::to_string(d.z); }

std::optional<Error> check_shape(const KernelInfo& k, Dim3 grid, Dim3 block, uint32_t dynamic_shared) {
  auto bad = [&](const std::string& why) { return Error{GW_ERROR_INVALID_CONFIGURATION, "launch of " + k.name + " (grid " + shape_text(grid) + ", block " + shape_text(block) + "): " + why}; };
  if (!grid.count() || !block.count()) return bad("a dimension is zero");
  if (block.x > 1024 || block.y > 1024 || block.z > 1024 || block.count() > 1024) return bad("a block has at most 1024 threads");
  for (int a = 0; a < 3; a++) {
    if (uint64_t(grid[a]) * block[a] > 1ull << 31) return bad("more than 2^31 threads along one axis");
    if (k.required_block[a] && block[a] != k.required_block[a]) {
      return bad("the kernel requires blocks of " + shape_text({k.required_block[0], std::max(1u, k.required_block[1]), std::max(1u, k.required_block[2])}));
    }
  }
  const uint64_t most = uint64_t(k.max_block[0]) * std::max(1u, k.max_block[1]) * std::max(1u, k.max_block[2]);
  if (most && block.count() > most) return bad("the kernel allows at most " + std::to_string(most) + " threads per block");
  if (dynamic_shared > 64u << 20) return bad("more than 64 MB of shared memory");
  return std::nullopt;
}

uint32_t shared_bytes(const KernelInfo& k, uint32_t dynamic_shared) { return dynamic_shared ? ((k.static_shared + 15) & ~15u) + dynamic_shared : k.static_shared; }

}  // namespace

bool is_general(const CompileSpec& s) { return s.guards.empty() && !s.grid.x && !s.grid.y && !s.grid.z; }
bool is_general(const Variant& v) { return v.traits.guards.empty() && !v.spec.grid.x && !v.spec.grid.y && !v.spec.grid.z; }

std::unique_ptr<Kernel> make_kernel(Program::Impl& program, std::vector<Program::Impl*> programs, std::shared_ptr<const KernelData> data, VariableMap variables) {
  static std::atomic<uint64_t> next_id{1};
  auto impl = std::make_unique<Kernel::Impl>();
  impl->program = &program;
  impl->programs = std::move(programs);
  impl->id = next_id++;
  impl->data = std::move(data);
  impl->variables = std::move(variables);
  Kernel::Impl* p = impl.get();
  auto kernel = std::make_unique<Kernel>(std::move(impl));
  p->self = kernel.get();
  return kernel;
}

Kernel::Kernel(std::unique_ptr<Impl> i) : p_(std::move(i)) {}
Kernel::~Kernel() {
  engine().queue.cancel(p_.get());
  p_->derived.remove([](Kernel&) { return true; });
  save_winners(*p_);
}
Kernel::Impl::~Impl() = default;

const std::string& Kernel::name() const { return p_->data->info.name; }
uint64_t Kernel::id() const { return p_->id; }
uint64_t Kernel::content_hash() const { return p_->data->content_hash; }
Program& Kernel::program() const { return *p_->program->self; }
const KernelInfo& Kernel::info() const { return p_->data->info; }
const analysis::KernelSummary& Kernel::summary() const { return p_->data->summary; }
std::span<const Range> Kernel::global_ranges() const { return p_->has_storage.load(std::memory_order_acquire) ? std::span<const Range>(p_->ranges) : std::span<const Range>(); }
std::shared_ptr<const std::string> Kernel::bitcode() const { return {p_->data, &p_->data->bitcode}; }

gwResult Kernel::with_ir(const std::function<gwResult(const llvm::Function&)>& fn) const {
  gwResult result = GW_ERROR_COMPILE;
  std::string why;
  // On the caller's thread, because fn refers to the caller's stack. Objects are leaked if fn crashes.
  const bool ok = run_guarded([&] {
    llvm::LLVMContext ctx;
    Expected<std::unique_ptr<llvm::Module>> m = parse_kernel(*p_->data, ctx);
    result = m.ok() ? fn(*(*m)->getFunction(name())) : set_error(m.error());
  }, &why);
  return ok ? result : set_error({GW_ERROR_COMPILE, "kernel " + name() + ": " + why});
}

// --- storage of module variables

gwResult Kernel::Impl::allocate_variables() {
  if (has_storage.load(std::memory_order_acquire)) return GW_OK;
  std::lock_guard lock(storage_mutex);
  if (has_storage.load(std::memory_order_relaxed)) return GW_OK;
  std::vector<Range> found;
  for (const std::string& name : data->info.globals) {
    const Variable& v = variables.find(name)->second;
    Expected<Program::Global> g = v.program->self->global(v.name);
    if (!g.ok()) return set_error(g.error());
    const auto at = reinterpret_cast<uintptr_t>(g->address);
    found.push_back({at, at + g->size});
  }
  ranges = std::move(found);
  has_storage.store(true, std::memory_order_release);
  return GW_OK;
}

std::map<std::string, void*, std::less<>> Kernel::Impl::addresses() const {
  std::map<std::string, void*, std::less<>> all;
  for (size_t i = 0; i < ranges.size(); i++) all[data->info.globals[i]] = reinterpret_cast<void*>(ranges[i].lo);
  return all;
}

// --- plans

Expected<LaunchPlan*> Kernel::plan(Dim3 grid, Dim3 block, uint32_t dynamic_shared, uint32_t contract) {
  Impl& k = *p_;
  contract &= kCodeContract;
  const uint64_t hash = shape_hash(grid, block, dynamic_shared, contract);
  auto same_shape = [&](const LaunchPlan& p) { return p.grid == grid && p.block == block && p.dynamic_shared == dynamic_shared && p.contract == contract; };
  if (LaunchPlan* p = k.plans.find(hash, same_shape)) return p;

  const uint8_t extents[3] = {extent_class(grid.x), extent_class(grid.y), extent_class(grid.z)};
  const uint64_t class_hash = shape_hash({extents[0], extents[1], extents[2]}, block, dynamic_shared, contract);
  auto same_class = [&](const ClassState& c) {
    return std::equal(extents, extents + 3, c.log2_grid) && c.block == block && c.dynamic_shared == dynamic_shared && c.contract == contract;
  };
  if (ClassState* c = k.classes.find(class_hash, same_class)) {
    if (LaunchPlan* any = c->any.load(std::memory_order_acquire)) return any;
  }

  const KernelInfo& info = k.data->info;
  if (auto wrong = check_shape(info, grid, block, dynamic_shared)) return *wrong;
  if (gwResult r = k.allocate_variables(); r != GW_OK) return Error{r, std::string(error_detail())};

  std::lock_guard lock(k.m);
  if (LaunchPlan* p = k.plans.find(hash, same_shape)) return p;
  ClassState* c = k.classes.find(class_hash, same_class);
  if (!c) {
    auto fresh = std::make_unique<ClassState>();
    c = fresh.get();
    c->kernel = this;
    c->block = block;
    c->dynamic_shared = dynamic_shared;
    c->contract = contract;
    std::copy(extents, extents + 3, c->log2_grid);
    c->key = class_hash;
    c->cost_known = !analysis::has_unknown(k.data->summary.cost);
    c->race.store(&c->race_state, std::memory_order_release);
    c->next = k.all_classes.load(std::memory_order_relaxed);
    k.owned_classes.push_back(std::move(fresh));
    k.classes.insert(class_hash, c);
    k.all_classes.store(c, std::memory_order_release);
  }
  if (LaunchPlan* any = c->any.load(std::memory_order_relaxed)) return any;
  const bool one_for_all = c->plans.size() >= kMaxPlansPerClass;
  if (one_for_all) grid = {0, 0, 0};

  auto fresh = std::make_unique<LaunchPlan>();
  LaunchPlan* p = fresh.get();
  p->kernel = this;
  p->cls = c;
  p->info = &info;
  p->summary = &k.data->summary;
  p->globals = k.ranges;
  p->grid = grid;
  p->block = block;
  p->dynamic_shared = dynamic_shared;
  p->shared_bytes = shared_bytes(info, dynamic_shared);
  p->contract = contract;
  p->mxcsr = info.mxcsr(contract);
  p->footprint = analysis::bind(k.data->summary.footprint, k.data->summary.cost, info, grid, block, dynamic_shared);
  p->fast.grid_xy = uint64_t(grid.y) << 32 | grid.x;
  p->fast.block_xy = uint64_t(block.y) << 32 | block.x;
  p->fast.grid_z = grid.z;
  p->fast.block_z = block.z;
  if (const Variant* v = c->best.load(std::memory_order_acquire)) p->fast.entry = v->inlined;
  c->plans.push_back(p);
  k.owned_plans.push_back(std::move(fresh));
  if (one_for_all) c->any.store(p, std::memory_order_release);
  else k.plans.insert(hash, p);
  return p;
}

// --- variants

uint32_t Kernel::Impl::standard_entries() const {
  const KernelInfo& k = data->info;
  uint32_t e = kBlocks;
  if (k.free_iteration_space()) {
    e |= kBox;
    if (!k.host_visible_effects && !k.uses_recursion && !k.local_bytes) e |= kInline;
  }
  return e;
}

CompileSpec Kernel::Impl::complete(CompileSpec spec, uint32_t entries) const {
  spec.isa = isa();
  spec.fp16 = use_fp16();
  spec.bf16 = use_bf16();
  spec.entries |= entries | kBlocks;
  if (spec.entries & kInline && !spec.inline_budget) spec.inline_budget = kInlineBudget;
  return spec;
}

Expected<const Variant*> Kernel::Impl::build(const CompileSpec& spec) {
  if (gwResult r = allocate_variables(); r != GW_OK) return Error{r, std::string(error_detail())};
  std::unique_lock lock(m);
  std::shared_ptr<Build>& entry = builds[spec.key()];
  if (!entry) entry = std::make_shared<Build>();
  std::shared_ptr<Build> b = entry;
  // A job that is still queued is taken over: we need the code now.
  if (b->state == Build::Waiting) {
    b->state = Build::Running;
    lock.unlock();
    Expected<BuiltCode> code = spec.backend == BackendId::Interp && !interpretable ? unsupported("there is no PTX of this kernel to interpret") : build_code(data, spec, addresses());
    lock.lock();
    if (code.ok()) {
      b->variant = std::make_unique<Variant>(std::move(code->variant));
      b->variant->id = next_variant++;
      b->code = std::move(code->owner);
      b->state = Build::Ready;
    } else {
      b->error = code.error();
      b->state = Build::Failed;
    }
    auto callbacks = std::exchange(b->done, {});
    built.notify_all();
    lock.unlock();
    for (auto& done : callbacks) done(b->variant.get());
    lock.lock();
  } else {
    if (b->state == Build::Ready) engine().cache_hits++;
    built.wait(lock, [&] { return b->state >= Build::Ready; });
  }
  if (b->state == Build::Ready) return static_cast<const Variant*>(b->variant.get());
  return b->error;
}

void Kernel::Impl::build_later(const CompileSpec& spec, Urgency urgency, std::function<void(const Variant*)> done) {
  {
    std::unique_lock lock(m);
    std::shared_ptr<Build>& entry = builds[spec.key()];
    const bool fresh = !entry;
    if (fresh) entry = std::make_shared<Build>();
    std::shared_ptr<Build> b = entry;
    if (b->state >= Build::Ready) {
      lock.unlock();
      if (done) done(b->variant.get());
      return;
    }
    if (done) b->done.push_back(std::move(done));
    if (!fresh) return;
  }
  auto job = [this, spec] { (void)build(spec); };
  if (config().background) engine().queue.submit(urgency, this, job);
  else job();
}

Expected<const Variant*> Kernel::variant(const CompileSpec& spec) { return p_->build(p_->complete(spec, kBlocks)); }
void Kernel::request(const CompileSpec& spec, std::function<void(const Variant*)> done) {
  p_->build_later(p_->complete(spec, kBlocks), Urgency::Background, std::move(done));
}

std::vector<Proposal> Kernel::Impl::propose(const GwLaunch& launch, uint32_t entries, uint32_t contract, Dim3 block) const {
  std::vector<Proposal> all;
  const std::string& only = config().backend;
  for (const auto& slot : engine().backends) {
    const Backend* b = slot.load(std::memory_order_acquire);
    if (!b || (!only.empty() && only != backend_name(b->id())) || (b->id() == BackendId::Interp && !interpretable)) continue;
    std::vector<Proposal> some;
    std::string why;
    if (!run_guarded([&] { some = b->propose(data->info, data->summary, launch, ranges, entries, contract); }, &why)) {
      log(1, "%s: %s cannot propose code: %s", data->info.name.c_str(), backend_name(b->id()), why.c_str());
      continue;
    }
    for (Proposal& p : some) {
      if (p.spec.block.x && !(p.spec.block == block)) continue;
      p.spec.backend = b->id();
      p.spec = complete(p.spec, entries);
      all.push_back(std::move(p));
    }
  }
  return all;
}

void Kernel::Impl::publish_best(ClassState& c, const Variant* v) {
  std::lock_guard lock(m);
  c.best.store(v, std::memory_order_release);
  for (LaunchPlan* p : c.plans) {
    if (v->inlined || !p->fast.entry) __atomic_store_n(&p->fast.entry, v->inlined, __ATOMIC_RELEASE);
  }
}

// Code of another class of the same kernel, contract and block runs any grid. The interpreter is not worth borrowing: this class would keep it, and pass it on.
const Variant* Kernel::Impl::borrow(const ClassState& c, uint32_t entries) {
  for (const ClassState* o = all_classes.load(std::memory_order_acquire); o; o = o->next) {
    if (o == &c || o->contract != c.contract || !(o->block == c.block)) continue;
    const Variant* v = o->best.load(std::memory_order_acquire);
    if (v && v->spec.backend != BackendId::Interp && (v->entries() & entries) == entries) return v;
  }
  return nullptr;
}

Expected<const Variant*> Kernel::ensure(LaunchPlan& p, const GwLaunch& launch, uint32_t entries) {
  Impl& k = *p_;
  ClassState& c = *state_of(p);
  auto suitable = [&]() -> const Variant* {
    const Variant* v = c.best.load(std::memory_order_acquire);
    return v && (v->entries() & entries) == entries ? v : nullptr;
  };
  if (const Variant* v = suitable()) return v;
  std::lock_guard one_at_a_time(c.ensure_mutex);
  if (const Variant* v = suitable()) return v;
  const Variant* borrowed = k.borrow(c, entries);
  if (borrowed && c.best.load(std::memory_order_acquire)) return borrowed;

  std::vector<Proposal> proposals = k.propose(launch, entries | k.standard_entries(), p.contract, p.block);
  std::erase_if(proposals, [](const Proposal& q) { return !is_general(q.spec); });
  std::stable_sort(proposals.begin(), proposals.end(), [](const Proposal& a, const Proposal& b) { return a.cost < b.cost; });
  recall_winner(k, c, &proposals);
  if (config().variant >= 0 && !proposals.empty()) {
    std::rotate(proposals.begin(), proposals.begin() + config().variant % int(proposals.size()), proposals.end());
    proposals.resize(1);
  }

  // Which one should this launch wait for?
  const double threads = double(launch.nblocks) * launch.threads_per_block / rt::num_slots();
  auto total_ns = [&](const Proposal& q) { return (on_disk(*k.data, q.spec) ? std::min(kDiskLoadUs, q.compile_us) : q.compile_us) * 1000 + q.cost * threads; };
  std::vector<std::pair<double, const Proposal*>> order;
  for (const Proposal& q : proposals) order.push_back({total_ns(q), &q});
  std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

  Error first_error = unsupported("no back end accepts kernel " + name());
  bool failed = false;
  auto attempt = [&](const CompileSpec& spec) -> const Variant* {
    Expected<const Variant*> v = k.build(spec);
    if (v.ok() && ((*v)->entries() & entries) == entries && is_general(**v)) return *v;
    if (!failed) first_error = v.ok() ? unsupported("kernel " + name() + ": " + backend_name(spec.backend) + " cannot provide the entries asked for") : v.error();
    failed = true;
    return nullptr;
  };
  // Borrowed code runs this launch. What is best for a small grid need not be best for a large one, so the class still gets its own proposals.
  const Variant* v = borrowed;
  double cost = 0;
  if (borrowed && !proposals.empty()) {
    const auto same = std::find_if(proposals.begin(), proposals.end(), [&](const Proposal& q) { return q.spec.key() == borrowed->spec.key(); });
    cost = (same != proposals.end() ? *same : proposals.back()).cost;
  }
  for (const auto& [ns, q] : order) {
    if (v) break;
    if ((v = attempt(q->spec))) { cost = q->cost; break; }
    if (config().strict) return first_error;
  }
  // Nobody proposed anything usable. The plain back ends get their chance even if they were not asked, unless one was forced.
  if (!v && !(config().strict && !config().backend.empty())) {
    for (BackendId id : {BackendId::Scalar, BackendId::Interp}) {
      CompileSpec spec;
      spec.backend = id;
      spec.contract = p.contract;
      if ((v = attempt(k.complete(spec, entries)))) break;
    }
  }
  if (!v) return first_error;
  if (failed) engine().fallbacks++;

  if (!c.best.load(std::memory_order_acquire) || (v->entries() & ~c.best.load()->entries())) k.publish_best(c, v);
  {
    std::lock_guard lock(c.race_state.m);
    c.proposals = proposals;
  }
  variant_arrived(c, v, cost);
  // The best one for later launches, if that is another one.
  if (!proposals.empty() && proposals[0].spec.key() != v->spec.key() && config().variant < 0) {
    const double expected = proposals[0].cost;
    k.build_later(proposals[0].spec, Urgency::Background, [&c, expected, entries](const Variant* better) {
      if (better && is_general(*better) && (better->entries() & entries) == entries) variant_arrived(c, better, expected);
    });
  }
  return v;
}

// --- derived kernels

Expected<Kernel*> Kernel::derive(const std::string& key, const std::function<gwResult(llvm::Module&, llvm::Function&, KernelInfo*)>& xform) {
  Impl& k = *p_;
  return k.derived.get(key, [&]() -> Expected<std::unique_ptr<Kernel>> {
    // On this thread, because xform refers to the caller's stack.
    Expected<std::shared_ptr<const KernelData>> data = Error{};
    std::string why;
    const bool ok = run_guarded([&] {
      llvm::LLVMContext ctx;
      std::string problems;
      collect_diagnostics(ctx, &problems);
      Expected<std::unique_ptr<llvm::Module>> m = parse_kernel(*k.data, ctx);
      if (!m.ok()) { data = m.error(); return; }
      KernelInfo info = k.data->info;
      if (gwResult r = xform(**m, *(*m)->getFunction(info.name), &info); r != GW_OK) { data = Error{r, std::string(error_detail())}; return; }
      data = make_kernel_data(**m, std::move(info));
    }, &why);
    if (!ok) return Error{GW_ERROR_COMPILE, "kernel " + name() + ", derivation " + key + ": " + why};
    if (!data.ok()) return data.error();
    VariableMap variables;
    for (const std::string& g : (*data)->info.globals) {
      const auto at = k.variables.find(g);
      if (at != k.variables.end()) variables[g] = at->second;
      else if (k.program->find(g)) variables[g] = {k.program, g};  // another variable of the program
      else return Error{GW_ERROR_NOT_FOUND, "kernel " + name() + ", derivation " + key + ": no module variable " + g};
    }
    return make_kernel(*k.program, k.programs, std::move(*data), std::move(variables));
  });
}

}  // namespace gw::jit
