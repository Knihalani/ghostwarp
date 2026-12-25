// corpus_test.cpp - real compiler output: the promises of base/kernel_ir.h hold for every canonical kernel, and every form of a kernel computes the same.
//
// For the second part each kernel is launched with made-up arguments: as it comes from lowering, in canonical form (both as scalar code with one fiber per GPU
// thread, see ir_machine.h) and in every variant that the registered back ends propose. Memory must be equal afterwards. Kernels that cannot live with such
// arguments crash in the first form already, so each one runs in a process of its own.
#include <gtest/gtest.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <span>
#include <sstream>

#include "../../ptx/tests/ir_machine.h"
#include "../../../tests/oracle/machine.h"
#include "jit/canonical.h"
#include "jit/engine/impl.h"
#include "ptx/frontend.h"
#include "runtime/pool.h"

namespace {

using namespace gw;

struct File { std::string name, text; std::shared_ptr<const ptx::Source> source; };

const std::vector<File>& corpus() {
  static const std::vector<File> all = [] {
    std::vector<std::filesystem::path> paths;
    for (const auto& f : std::filesystem::recursive_directory_iterator(GW_PTX_CORPUS)) if (f.path().extension() == ".ptx") paths.push_back(f.path());
    std::sort(paths.begin(), paths.end());
    std::vector<File> files;
    for (const auto& path : paths) {
      std::ifstream in(path);
      std::stringstream text;
      text << in.rdbuf();
      const std::string contents = text.str();
      const std::string_view view = contents;
      auto source = ptx::Source::parse({&view, 1});
      if (source.ok()) files.push_back({path.parent_path().filename().string() + "/" + path.filename().string(), contents, *source});
    }
    return files;
  }();
  return all;
}

std::string text_of(const llvm::Module& m) {
  std::string s;
  llvm::raw_string_ostream os(s);
  m.print(os, nullptr);
  return os.str();
}

// "" if equal, else the first line that is not.
std::string first_difference(const std::string& got, const std::string& want) {
  std::istringstream g(got), w(want);
  std::string a, b;
  while (true) {
    const bool more_g = bool(std::getline(g, a)), more_w = bool(std::getline(w, b));
    if (!more_g && !more_w) return "";
    if (!more_g || !more_w || a != b) return "got  " + (more_g ? a : "nothing") + "\nwant " + (more_w ? b : "nothing");
  }
}

// Every fact that a consumer reads, to compare two KernelInfo.
std::string facts(const KernelInfo& k) {
  std::ostringstream s;
  s << k.uses_barrier << k.uses_shared << k.uses_warp_ops << k.uses_atomics << k.uses_ordered_atomics << k.uses_f64 << k.uses_f16 << k.uses_recursion << k.may_spin
    << k.host_visible_effects << k.gid_only << k.extent_free << " local " << k.local_bytes << " params " << k.param_bytes;
  for (const Slot& x : k.slots) s << " (" << int(x.source) << "," << x.index << "," << x.offset << "," << int(x.size) << "," << int(x.kind) << ")";
  for (const std::string& g : k.globals) s << " " << g;
  return s.str();
}

// --- launches with made-up arguments

constexpr size_t kRegion = 256 << 10, kRegions = 8, kGuard = size_t(1) << 32;
constexpr uint32_t kDynamicShared = 64 << 10;

// Memory that both forms of a kernel work on, in the middle of a large hole, so that wild accesses fault.
class Arena {
 public:
  Arena() {
    char* hole = static_cast<char*>(mmap(nullptr, kGuard, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    base_ = hole + kGuard / 2;
    mprotect(base_, size(), PROT_READ | PROT_WRITE);
  }
  static constexpr size_t size() { return kRegion * kRegions; }
  char* pointer(size_t i) const { return base_ + kRegion * (i % kRegions) + kRegion / 2; }  // room on both sides
  // Small integers, or floating-point numbers around zero with some special ones. Only the part near the pointers is filled.
  void fill(bool floats) {
    std::mt19937 random(7);
    for (size_t r = 0; r < kRegions; r++) {
      auto* p = reinterpret_cast<uint32_t*>(pointer(r));
      for (size_t i = 0; i < kUsed / 4; i++) {
        const uint32_t x = uint32_t(random());
        const float f = x % 97 == 0 ? 0.0f : x % 89 == 0 ? 1e-41f : float(int32_t(x)) * 0x1p-29f;
        p[i] = floats ? std::bit_cast<uint32_t>(f) : x % 61;
      }
    }
  }
  std::vector<char> contents() const { return {base_, base_ + size()}; }
  void restore(const std::vector<char>& c) { std::memcpy(base_, c.data(), c.size()); }

 private:
  static constexpr size_t kUsed = 64 << 10;
  char* base_;
};

// The module variables of a program, set to their initial values by reset().
class Variables {
 public:
  Variables(const ptx::Source& s, jit::Program& program) : source_(s) {
    for (const ptx::GlobalVar& v : s.globals()) {
      const auto g = program.global(v.name);
      if (g.ok()) storage_[v.name] = {static_cast<char*>(g->address), g->size}, symbols_[v.name] = g->address;
    }
  }
  const gwt::IrMachine::Symbols& symbols() const { return symbols_; }
  void reset() {
    for (const ptx::GlobalVar& v : source_.globals()) {
      const auto at = storage_.find(v.name);
      if (at == storage_.end()) continue;
      char* const bytes = at->second.data();
      std::memset(bytes, 0, at->second.size());
      if (!v.init.empty()) std::memcpy(bytes, v.init.data(), v.init.size());
      for (const auto& r : v.relocs) {
        const uint64_t a = (r.is_function ? source_.function_token(r.symbol) : uint64_t(symbols_[r.symbol])) + uint64_t(r.addend);
        std::memcpy(bytes + r.offset, &a, 8);
      }
    }
  }
  std::string contents() const {
    std::string all;
    for (const auto& [name, bytes] : storage_) all.append(bytes.data(), bytes.size());
    return all;
  }

 private:
  const ptx::Source& source_;
  std::map<std::string, std::span<char>> storage_;
  gwt::IrMachine::Symbols symbols_;
};

struct Arguments {
  alignas(64) char bytes[4096 + 64] = {};
  Arguments(const KernelInfo& k, const Arena& arena, bool floats) {
    size_t pointers = 0;
    for (const Slot& s : k.slots) {
      if (s.source != Slot::Param || s.offset + s.size > 4096) continue;
      auto put = [&](auto v) { std::memcpy(bytes + s.offset, &v, std::min(sizeof v, size_t(s.size))); };
      if (s.kind == ParamKind::Pointer) put(uint64_t(arena.pointer(pointers++)));
      else if (s.kind == ParamKind::Float && s.size == 8) put(floats ? 0.75 : 3.0);
      else if (s.kind == ParamKind::Float && s.size == 4) put(floats ? -1.25f : 2.0f);
      else put(uint64_t(floats ? 9 : 37));
    }
  }
};

// What the child process reports.
struct Report {
  char running[64];                  // what is being run at the moment; "" outside of launches
  bool reference;                    // that is the kernel as it comes from lowering, from which the right results are taken
  int compared;                      // launches whose result was checked in canonical form
  int ambiguous;                     // sets of arguments for which every launch has a data race or leaves the rules of PTX in another way
  int by_backend[8];                 // launches of compiled variants
  int agreed;                        // and those among them whose result was checked
  int refused;                       // launches that a variant ended with GW_ERROR_NOT_SUPPORTED
  char difference[600];
};

// Which NaN comes out of an operation on two NaNs depends on the order of its operands, which LLVM may choose. `halves`: the kernel uses f16.
bool same_number(uint32_t a, uint32_t b, bool halves) {
  if (a == b || (std::isnan(std::bit_cast<float>(a)) && std::isnan(std::bit_cast<float>(b)))) return true;
  auto same_half = [](uint32_t x, uint32_t y) { return x == y || ((x & 0x7FFF) > 0x7C00 && (y & 0x7FFF) > 0x7C00); };
  return halves && same_half(a & 0xFFFF, b & 0xFFFF) && same_half(a >> 16, b >> 16);
}

// Runs one kernel in every form there is and compares what it leaves in memory.
class Comparison {
 public:
  Comparison(const File& file, const std::string& kernel, Report* report) : file_(file), name_(kernel), report_(report) {}

  void run() {
    const ptx::Source& source = *file_.source;
    auto lower = [&](llvm::LLVMContext& ctx) { return std::move(*ptx::lower(source, name_, ctx)); };
    auto ctx1 = std::make_unique<llvm::LLVMContext>(), ctx2 = std::make_unique<llvm::LLVMContext>();
    ptx::Lowered plain = lower(*ctx1), canonical = lower(*ctx2);
    if (!jit::canonicalise(*canonical.module, &canonical.info).ok()) return;
    info_ = canonical.info;
    if (info_.may_spin) return;  // the fibers of the machine do not take turns

    const std::string_view text = file_.text;
    auto program = jit::Program::load({&text, 1}, {});
    if (!program.ok()) return fail(program.error().detail);
    auto k = (*program)->kernel(name_);
    if (!k.ok()) return fail(k.error().detail);
    Variables variables(source, **program);
    variables_ = &variables;
    report_->reference = true;
    gwt::IrMachine first(std::move(plain), std::move(ctx1), variables.symbols());
    report_->reference = false;
    gwt::IrMachine second(std::move(canonical), std::move(ctx2), variables.symbols());
    for (bool floats : {false, true}) {
      const Arguments arguments(info_, arena_, floats);
      // Kernels that look only at threadIdx.x have races in blocks with several rows, but not in flat ones.
      for (bool flat : {false, true}) {
        GwLaunch launch = make_launch(arguments, flat);
        arena_.fill(floats);
        before_ = arena_.contents();

        report_->reference = true;
        std::string said;
        execute("lowered form", [&] { said = first.run(launch); });
        report_->reference = false;
        want_ = arena_.contents();
        want_variables_ = variables.contents();

        execute("canonical form", [&] {
          const std::string says = second.run(launch);
          if (says != said) fail("says '" + says + "' instead of '" + said + "'");
        });
        check();
        if (*report_->difference) return;
        report_->compared++;
        ambiguous_ = !well_defined(launch);
        if (said.empty()) run_variants(**k, launch);
        if (*report_->difference) return;
        if (!ambiguous_) break;
      }
      report_->ambiguous += ambiguous_;
    }
  }

 private:
  GwLaunch make_launch(const Arguments& arguments, bool flat) const {
    GwLaunch launch;
    launch.params = arguments.bytes;
    const uint32_t grid[3] = {3, flat ? 1u : 2u, 1}, block[3] = {flat ? 64u : 8u, flat ? 1u : 5u, 1};
    for (int a = 0; a < 3; a++) {
      launch.nblocks *= launch.grid[a] = grid[a];
      launch.threads_per_block *= launch.block[a] = info_.required_block[0] ? std::max(1u, info_.required_block[a]) : block[a];
    }
    launch.dynamic_shared = (info_.static_shared + 15) & ~15u;
    launch.shared_bytes = launch.dynamic_shared + kDynamicShared;
    return launch;
  }

  // Everything that a back end proposes for the launch. Refusing a kernel is allowed, failing is not.
  void run_variants(jit::Kernel& k, GwLaunch launch) {
    auto plan = k.plan({launch.grid[0], launch.grid[1], launch.grid[2]}, {launch.block[0], launch.block[1], launch.block[2]}, kDynamicShared, 0);
    if (!plan.ok()) return fail(plan.error().detail);
    launch.plan = *plan;
    launch.shared_bytes = (*plan)->shared_bytes;
    for (const auto& slot : jit::engine().backends) {
      const jit::Backend* backend = slot.load();
      if (!backend) continue;
      for (const jit::Proposal& p : backend->propose(k.info(), k.summary(), launch, k.global_ranges(), jit::kBlocks, 0)) {
        jit::CompileSpec spec = p.spec;
        const std::string name = std::string(jit::backend_name(spec.backend)) + ", effort " + std::to_string(spec.effort);
        const auto v = k.variant(spec);
        if (!v.ok() && v.code() == GW_ERROR_NOT_SUPPORTED) continue;
        if (!v.ok()) return fail(name + ": " + v.error().detail);
        if (!jit::admissible(**v, **plan, launch, nullptr)) continue;
        WorkerCtx worker;
        // Shared memory starts as zeros, as in the machine, because some kernels read what they never wrote.
        std::vector<char> shared(launch.shared_bytes + 64), frame((*v)->traits.frame_bytes(launch.threads_per_block, launch.nblocks * launch.threads_per_block) + 64, 0x55);
        auto aligned = [](std::vector<char>& b) { return reinterpret_cast<char*>((uintptr_t(b.data()) + 63) & ~uintptr_t(63)); };
        worker.shared = aligned(shared), worker.shared_cap = launch.shared_bytes;
        worker.frame = aligned(frame), worker.frame_cap = frame.size() - 64;
        struct Call { const jit::Variant* v; const GwLaunch* launch; WorkerCtx* worker; } call{*v, &launch, &worker};
        rt::Fault fault = rt::kNoFault;
        execute(name, [&] {
          rt::RegionOptions options;
          options.mxcsr = (*plan)->mxcsr;
          fault = rt::run_inline(1, [](void* p, uint32_t, uint32_t, uint32_t) { auto& c = *static_cast<Call*>(p); c.v->blocks(c.launch, c.worker, 0, c.launch->nblocks); }, &call, options);
        });
        if (rt::fault_code(fault) == GW_ERROR_NOT_SUPPORTED) {  // the interpreter finds out only when it gets there
          report_->refused++;
          continue;
        }
        if (fault != rt::kNoFault) return fail("ends with error " + std::to_string(int(rt::fault_code(fault))));
        if (!info_.uses_ordered_atomics && !ambiguous_) check(), report_->agreed++;  // otherwise results depend on the order of the threads, which is up to the back end
        if (*report_->difference) return;
        report_->by_backend[int(spec.backend)]++;
      }
    }
  }

  // Whether the launch has only one correct result. Many corpus kernels exist to exercise the compiler: all their threads update the same elements, or
  // each writes to those of its neighbours. Variants must survive such launches but need not agree with the reference. The independent oracle decides.
  bool well_defined(const GwLaunch& launch) {
    gwref::Module module = gwref::Module::parse(std::string(file_.text));
    gwref::Machine machine(module);
    machine.options.detect_races = true;
    machine.print = [](const std::string&) {};
    machine.add_region(arena_.pointer(0) - kRegion / 2, Arena::size(), "arena");
    bool finished = false;
    report_->reference = true;  // running out of time here is not the engine's fault
    execute("the oracle", [&] {
      try {
        const auto* bytes = static_cast<const uint8_t*>(launch.params);
        machine.launch(name_, {launch.grid[0], launch.grid[1], launch.grid[2]}, {launch.block[0], launch.block[1], launch.block[2]},
                       {bytes, bytes + info_.param_bytes}, kDynamicShared);
        finished = true;
      } catch (const std::exception&) {  // reads what was never declared, waits for threads that have left, and so on
      }
    });
    report_->reference = false;
    return finished && machine.stats.race_count == 0;
  }

  template <class Fn> void execute(const std::string& what, Fn fn) {
    arena_.restore(before_);
    variables_->reset();
    std::snprintf(report_->running, sizeof report_->running, "%s", what.c_str());
    last_ = what;
    fn();
    *report_->running = 0;
  }
  void check() {
    if (variables_->contents() != want_variables_) fail("module variables differ");
    const std::vector<char> got = arena_.contents();
    const auto* w = reinterpret_cast<const uint32_t*>(want_.data());
    const auto* g = reinterpret_cast<const uint32_t*>(got.data());
    for (size_t i = 0; i < want_.size() / 4; i++) {
      if (same_number(w[i], g[i], info_.uses_f16)) continue;
      char text[120];
      std::snprintf(text, sizeof text, "argument %zu, byte %zd: %08x should be %08x", i * 4 / kRegion, ssize_t(i * 4 % kRegion) - ssize_t(kRegion / 2), g[i], w[i]);
      return fail(text);
    }
  }
  void fail(const std::string& why) {
    if (!*report_->difference) std::snprintf(report_->difference, sizeof report_->difference, "%s: %s", last_.c_str(), why.c_str());
  }

  const File& file_;
  const std::string& name_;
  Report* report_;
  KernelInfo info_;
  Arena arena_;
  Variables* variables_ = nullptr;
  std::string last_ = "loading";
  std::vector<char> before_, want_;
  std::string want_variables_;
  bool ambiguous_ = false;
};

}  // namespace

TEST(Corpus, PromisesHoldForEveryKernel) {
  size_t kernels = 0;
  for (const File& f : corpus()) {
    for (const std::string& name : f.source->kernels()) {
      SCOPED_TRACE(f.name + ", " + name);
      llvm::LLVMContext ctx;
      auto low = ptx::lower(*f.source, name, ctx);
      ASSERT_TRUE(low.ok()) << low.error().detail;
      auto k = jit::canonicalise(*low->module, &low->info);
      ASSERT_TRUE(k.ok()) << k.error().detail;
      const char* wrong = jit::verify_canonical(**k, low->info);
      EXPECT_EQ(wrong, nullptr) << wrong;
      const std::string text = text_of(*low->module), known = facts(low->info);
      ASSERT_TRUE(jit::canonicalise(*low->module, &low->info).ok());
      EXPECT_EQ(first_difference(text_of(*low->module), text), "") << "not idempotent";
      EXPECT_EQ(facts(low->info), known);
      kernels++;
    }
  }
  EXPECT_GT(kernels, 100u);
}

TEST(Corpus, EveryFormComputesTheSame) {
  auto* report = static_cast<Report*>(mmap(nullptr, sizeof(Report), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
  int equal = 0, not_runnable = 0, ambiguous = 0, agreed = 0, by_backend[8] = {};
  std::set<std::string> seen;
  const char* const only = std::getenv("JIT_CORPUS_ONLY");  // part of a file name: runs only that and shows what the child says
  for (const File& f : corpus()) {
    if (only && f.name.find(only) == std::string::npos) continue;
    for (const std::string& name : f.source->kernels()) {
      {
        llvm::LLVMContext ctx;
        auto low = ptx::lower(*f.source, name, ctx);
        if (!low.ok() || !seen.insert(text_of(*low->module)).second) continue;  // many kernels are the same in several flavours
      }
      std::memset(static_cast<void*>(report), 0, sizeof *report);
      std::fflush(nullptr);  // or the child prints it as well
      const pid_t child = fork();
      if (!child) {
        const itimerval limit = {{0, 0}, {6, 0}};  // of CPU time: some kernels never end with such arguments
        setitimer(ITIMER_VIRTUAL, &limit, nullptr);
        // "symbol not found" for functions that the machine lacks, and what the kernels print
        if (!only && (!std::freopen("/dev/null", "w", stderr) || !std::freopen("/dev/null", "w", stdout))) _exit(2);
        Comparison(f, name, report).run();
        _exit(0);
      }
      int status = 0;
      waitpid(child, &status, 0);
      const bool died = !WIFEXITED(status) || WEXITSTATUS(status);
      EXPECT_FALSE(died && !report->reference) << f.name << ", " << name << ": " << (*report->running ? report->running : "the engine") << " crashes, status " << status;
      EXPECT_STREQ(report->difference, "") << f.name << ", " << name;
      for (int i = 0; i < 8; i++) by_backend[i] += report->by_backend[i];
      if (report->refused) std::printf("%s, %s: a variant does not support something it meets on the way\n", f.name.c_str(), name.c_str());
      ambiguous += report->ambiguous > 0, agreed += report->agreed;
      if (report->compared) equal++;
      else not_runnable++;
    }
  }
  munmap(report, sizeof *report);
  std::printf("%d kernels compared, %d of them have races or worse in every shape, %d cannot run with made-up arguments\n", equal, ambiguous, not_runnable);
  std::printf("%d launches of variants gave the reference's results\n", agreed);
  for (int i = 0; i <= int(jit::BackendId::Reform); i++) std::printf("%d launches of %s variants\n", by_backend[i], jit::backend_name(jit::BackendId(i)));
  EXPECT_TRUE(only || equal > 60) << equal;
  EXPECT_TRUE(only || agreed > 100) << agreed;
}
