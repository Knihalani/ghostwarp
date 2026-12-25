// corpus_test.cpp - canonicalise() on real compiler output: the promises of base/kernel_ir.h hold for every kernel, and it still computes the same.
//
// For the second part every kernel is launched with made-up arguments, once as it comes from lowering and once canonicalised, each in scalar form with one fiber
// per GPU thread. Memory must be equal afterwards. Kernels that cannot live with such arguments crash in both forms, so each one runs in a process of its own.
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
#include <sstream>

#include "../../ptx/tests/ir_machine.h"
#include "jit/canonical.h"
#include "ptx/frontend.h"

namespace {

using namespace gw;

struct File { std::string name; std::shared_ptr<const ptx::Source> source; };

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
      if (source.ok()) files.push_back({path.parent_path().filename().string() + "/" + path.filename().string(), *source});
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

constexpr size_t kRegion = 512 << 10, kRegions = 16, kGuard = size_t(1) << 32;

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
  static constexpr size_t kUsed = 128 << 10;
  char* base_;
};

// Storage of module variables, set to its initial value by reset().
class Variables {
 public:
  explicit Variables(const ptx::Source& s) : source_(s) {
    for (const ptx::GlobalVar& v : s.globals()) storage_[v.name].resize(std::max<size_t>(v.size, 64) / 8 + 9);
    for (auto& [name, words] : storage_) symbols_[name] = words.data();
  }
  const gwt::IrMachine::Symbols& symbols() const { return symbols_; }
  void reset() {
    for (const ptx::GlobalVar& v : source_.globals()) {
      auto& words = storage_[v.name];
      std::fill(words.begin(), words.end(), 0);
      if (!v.init.empty()) std::memcpy(words.data(), v.init.data(), v.init.size());
      for (const auto& r : v.relocs) {
        const uint64_t a = (r.is_function ? source_.function_token(r.symbol) : uint64_t(symbols_[r.symbol])) + uint64_t(r.addend);
        std::memcpy(reinterpret_cast<char*>(words.data()) + r.offset, &a, 8);
      }
    }
  }
  std::vector<uint64_t> contents() const {
    std::vector<uint64_t> all;
    for (const auto& [name, words] : storage_) all.insert(all.end(), words.begin(), words.end());
    return all;
  }

 private:
  const ptx::Source& source_;
  std::map<std::string, std::vector<uint64_t>> storage_;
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
  enum Stage : int { Preparing, Lowered, Canonical, Finished } stage;
  int compared;                      // launches that gave a result in both forms
  char difference[400];
};

bool same_number(uint32_t a, uint32_t b) {
  // Which NaN comes out of an operation on two NaNs depends on the order of its operands, which LLVM may choose.
  return a == b || (std::isnan(std::bit_cast<float>(a)) && std::isnan(std::bit_cast<float>(b)));
}

void compare(const ptx::Source& source, const std::string& kernel, Report* report) {
  auto lower = [&](llvm::LLVMContext& ctx) { return std::move(*ptx::lower(source, kernel, ctx)); };
  auto ctx1 = std::make_unique<llvm::LLVMContext>(), ctx2 = std::make_unique<llvm::LLVMContext>();
  ptx::Lowered plain = lower(*ctx1), canonical = lower(*ctx2);
  if (!jit::canonicalise(*canonical.module, &canonical.info).ok()) _exit(0);
  const KernelInfo k = canonical.info;
  if (k.may_spin) _exit(0);  // fibers do not take turns
  Variables variables(source);
  gwt::IrMachine first(std::move(plain), std::move(ctx1), variables.symbols()), second(std::move(canonical), std::move(ctx2), variables.symbols());
  Arena arena;
  for (bool floats : {false, true}) {
    const Arguments arguments(k, arena, floats);
    GwLaunch launch;
    launch.params = arguments.bytes;
    const uint32_t grid[3] = {3, 2, 1}, block[3] = {8, 5, 1};
    launch.nblocks = launch.threads_per_block = 1;
    for (int a = 0; a < 3; a++) {
      launch.nblocks *= launch.grid[a] = grid[a];
      launch.threads_per_block *= launch.block[a] = k.required_block[0] ? std::max(1u, k.required_block[a]) : block[a];
    }
    launch.dynamic_shared = (k.static_shared + 15) & ~15u;
    launch.shared_bytes = launch.dynamic_shared + 65536;
    arena.fill(floats);
    variables.reset();
    const std::vector<char> before = arena.contents();

    report->stage = Report::Lowered;
    const std::string said1 = first.run(launch);
    const std::vector<char> want = arena.contents();
    const std::vector<uint64_t> want_variables = variables.contents();
    arena.restore(before);
    variables.reset();
    report->stage = Report::Canonical;
    const std::string said2 = second.run(launch);
    const std::vector<char> got = arena.contents();
    if (said1 != said2) std::snprintf(report->difference, sizeof report->difference, "one says '%s', the other '%s'", said1.c_str(), said2.c_str());
    if (want_variables != variables.contents()) std::snprintf(report->difference, sizeof report->difference, "module variables differ");
    const auto* w = reinterpret_cast<const uint32_t*>(want.data());
    const auto* g = reinterpret_cast<const uint32_t*>(got.data());
    for (size_t i = 0; i < want.size() / 4; i++) {
      if (same_number(w[i], g[i])) continue;
      std::snprintf(report->difference, sizeof report->difference, "launch %d: argument %zu, byte %zd: %08x should be %08x", int(floats), i * 4 / kRegion,
                    ssize_t(i * 4 % kRegion) - ssize_t(kRegion / 2), g[i], w[i]);
      break;
    }
    if (*report->difference) break;
    report->compared++;
  }
  report->stage = Report::Finished;
}

}  // namespace

TEST(CanonicalCorpus, PromisesHoldForEveryKernel) {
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

TEST(CanonicalCorpus, KernelsComputeTheSame) {
  auto* report = static_cast<Report*>(mmap(nullptr, sizeof(Report), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
  int equal = 0, not_runnable = 0;
  std::set<std::string> seen;
  for (const File& f : corpus()) {
    for (const std::string& name : f.source->kernels()) {
      {
        llvm::LLVMContext ctx;
        auto low = ptx::lower(*f.source, name, ctx);
        if (!low.ok() || !seen.insert(text_of(*low->module)).second) continue;  // many kernels are the same in several flavours
      }
      std::memset(static_cast<void*>(report), 0, sizeof *report);
      const pid_t child = fork();
      if (!child) {
        const itimerval limit = {{0, 0}, {2, 0}};  // of CPU time: some kernels never end with such arguments
        setitimer(ITIMER_VIRTUAL, &limit, nullptr);
        if (!std::freopen("/dev/null", "w", stderr)) _exit(2);  // "symbol not found" for functions that the machine lacks
        compare(*f.source, name, report);
        _exit(0);
      }
      int status = 0;
      waitpid(child, &status, 0);
      const bool died = !WIFEXITED(status) || WEXITSTATUS(status);
      EXPECT_FALSE(died && report->stage == Report::Canonical) << f.name << ", " << name << ": only the canonical form crashes, status " << status;
      EXPECT_STREQ(report->difference, "") << f.name << ", " << name;
      if (report->compared) equal++;
      else not_runnable++;
    }
  }
  munmap(report, sizeof *report);
  std::printf("%d kernels compared, %d cannot run with made-up arguments\n", equal, not_runnable);
  EXPECT_GT(equal, 60);
}
