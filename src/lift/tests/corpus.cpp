#include "corpus.h"

#include "corpus_impl.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>

#include "base/kernel_ir.h"
#include "support/mini_jit.h"

namespace gwt {

using namespace gw;

static std::string path_of(const std::string& file) { return LIFT_CORPUS "/" + file; }

// Without its data a test would pass by doing nothing.
[[noreturn]] static void missing(const std::string& file) {
  std::fprintf(stderr, "corpus: cannot read %s\n", path_of(file).c_str());
  std::abort();
}

// ---- cases ----------------------------------------------------------------------------------------------------------------------------------------

bool Argument::is_array() const { return std::strchr("fdijbh", kind) != nullptr; }
uint32_t Argument::element_bytes() const { return kind == 'd' ? 8 : kind == 'b' ? 1 : kind == 'h' ? 2 : 4; }

std::vector<Case> read_cases(const std::string& file) {
  std::ifstream in(path_of(file + ".cases"));
  if (!in) missing(file + ".cases");
  std::vector<Case> all;
  for (std::string line; std::getline(in, line);) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream words(line);
    Case c;
    std::string shape, word;
    words >> c.kernel >> shape;
    c.text = line;
    std::sscanf(shape.c_str(), "%u,%u,%u,%u,%u,%u", &c.grid[0], &c.grid[1], &c.grid[2], &c.block[0], &c.block[1], &c.block[2]);
    while (words >> word) c.arguments.push_back({word[0], std::atof(word.c_str() + 1)});
    all.push_back(c);
  }
  return all;
}

// ---- memory ---------------------------------------------------------------------------------------------------------------------------------------

static float special_value(std::mt19937& random, float usual) {
  static const float kSmall[] = {0.0f, -0.0f, 1e-41f, -3e-39f, 1.2e-38f}, kLarge[] = {INFINITY, -INFINITY, NAN, 3e38f, -2e38f};
  const uint32_t q = random() % 6000;
  return q < 300 ? kSmall[q % 5] : q < 304 ? kLarge[random() % 5] : usual;
}
World::World(const Case& c, unsigned seed, Memory memory, bool special_values) {
  constexpr size_t kPage = 4096, kPad = 65536;
  std::mt19937 random(seed);
  size_t used = 0;
  const auto push = [&](const void* value, size_t bytes) {
    used = (used + bytes - 1) / bytes * bytes;
    std::memcpy(params_ + used, value, bytes);
    used += bytes;
  };
  for (const Argument& a : c.arguments) {
    if (!a.is_array()) {
      const int32_t i = int32_t(int64_t(a.value));
      const int64_t l = int64_t(a.value);
      const float f = float(a.value);
      switch (a.kind) {
        case 'I': case 'U': push(&i, 4); break;
        case 'L': push(&l, 8); break;
        case 'F': push(&f, 4); break;
        default: push(&a.value, 8);
      }
      continue;
    }
    const size_t bytes = size_t(a.value) * a.element_bytes(), whole = (bytes + kPage - 1) & ~(kPage - 1);
    const size_t total = memory == Guarded ? whole + 2 * kPage : (whole + 2 * kPad);
    char* const map = static_cast<char*>(mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (map == MAP_FAILED) std::abort();
    char* const begin = memory == Guarded ? map + kPage + whole - bytes : map + kPad;
    if (memory == Guarded) {
      mprotect(map, kPage, PROT_NONE);
      mprotect(map + kPage + whole, kPage, PROT_NONE);
    }
    char* const from = memory == Guarded ? begin : map;
    const size_t elements = (memory == Guarded ? bytes : total) / a.element_bytes();
    for (size_t i = 0; i < elements; i++) {
      char* const at = from + i * a.element_bytes();
      const uint32_t r = uint32_t(random());
      switch (a.kind) {
        case 'f': {
          float v = float(int(r % 200001) - 100000) * 1e-5f;
          if (special_values) v = special_value(random, v);
          std::memcpy(at, &v, 4);
          break;
        }
        case 'd': { const double v = double(int32_t(r) >> 4) * 1e-8; std::memcpy(at, &v, 8); break; }
        case 'i': std::memcpy(at, &r, 4); break;
        case 'j': { const uint32_t v = r % 64; std::memcpy(at, &v, 4); break; }
        case 'b': *at = char(r >> 8); break;
        default: { const uint16_t v = uint16_t(r >> 8); std::memcpy(at, &v, 2); }
      }
    }
    arrays_.push_back({a.kind, from, elements * a.element_bytes(), map, total});
    push(&begin, 8);
  }
  launch.params = params_;
  launch.nblocks = 1, launch.threads_per_block = 1;
  for (int a = 0; a < 3; a++) {
    launch.grid[a] = c.grid[a], launch.block[a] = c.block[a];
    launch.nblocks *= c.grid[a], launch.threads_per_block *= c.block[a];
  }
  launch.shared_bytes = 48 * 1024;
}
World::~World() {
  for (const Array& a : arrays_) munmap(a.map, a.map_bytes);
}
std::string World::difference(const World& expected, double tolerance) const {
  for (size_t i = 0; i < arrays_.size(); i++) {
    const Array &a = arrays_[i], &b = expected.arrays_[i];
    if (!std::memcmp(a.begin, b.begin, a.bytes)) continue;
    const size_t step = a.kind == 'f' ? 4 : a.kind == 'd' ? 8 : 1;
    double largest = 0;
    if (a.kind == 'f' && tolerance > 0)
      for (size_t k = 0; k < a.bytes / 4; k++) {
        float v;
        std::memcpy(&v, b.begin + k * 4, 4);
        if (std::isfinite(v)) largest = std::max(largest, double(std::fabs(v)));
      }
    for (size_t k = 0; k < a.bytes / step; k++) {
      if (!std::memcmp(a.begin + k * step, b.begin + k * step, step)) continue;
      double x = double(uint8_t(a.begin[k])), y = double(uint8_t(b.begin[k]));
      if (a.kind == 'f') {
        float u, v;
        std::memcpy(&u, a.begin + k * 4, 4), std::memcpy(&v, b.begin + k * 4, 4);
        x = u, y = v;
        if (std::isfinite(x) && std::isfinite(y) && std::fabs(x - y) <= tolerance * largest) continue;
      } else if (a.kind == 'd') {
        std::memcpy(&x, a.begin + k * 8, 8), std::memcpy(&y, b.begin + k * 8, 8);
      }
      if (x != x && y != y) continue;
      char text[160];
      std::snprintf(text, sizeof text, "argument %zu, element %zu: %.9g instead of %.9g", i, k, x, y);
      return text;
    }
  }
  return {};
}

// ---- kernels --------------------------------------------------------------------------------------------------------------------------------------

namespace {
struct Position { uint32_t tid[3], ntid[3], ctaid[3], nctaid[3]; } here;  // of the thread that runs
template <int A> uint32_t tid() { return here.tid[A]; }
template <int A> uint32_t ntid() { return here.ntid[A]; }
template <int A> uint32_t ctaid() { return here.ctaid[A]; }
template <int A> uint32_t nctaid() { return here.nctaid[A]; }

// The threads of a block as fibers: a barrier switches to the next one.
struct Fiber {
  ucontext_t context;
  std::unique_ptr<char[]> stack;
  bool done = false;
};
std::vector<Fiber> fibers;
ucontext_t scheduler;
size_t running;
void barrier(char*) { swapcontext(&fibers[running].context, &scheduler); }

float ptx_min(float a, float b) { return a != a ? b : b != b ? a : a == b ? (std::signbit(a) ? a : b) : std::min(a, b); }
float ptx_max(float a, float b) { return a != a ? b : b != b ? a : a == b ? (std::signbit(a) ? b : a) : std::max(a, b); }

using KernelFn = void (*)(const void*, char*);
struct Start { KernelFn fn; const void* params; char* shared; } start;
void fiber_main() {
  start.fn(start.params, start.shared);
  fibers[running].done = true;
  swapcontext(&fibers[running].context, &scheduler);
}

// The way out of a kernel that misbehaves.
sigjmp_buf escape;
int64_t fuel;
void burn() {
  if (--fuel < 0) siglongjmp(escape, 1);
}
void on_signal(int) { siglongjmp(escape, 1); }

void replace_all(std::string& s, const std::string& from, const std::string& to) {
  for (size_t at = 0; (at = s.find(from, at)) != s.npos; at += to.size()) s.replace(at, from.size(), to);
}
// The slot that a load from the parameter block reads.
bool parameter_offset(const llvm::Function& F, const llvm::Value* p, int64_t& offset) {
  llvm::APInt sum(64, 0);
  if (p->stripAndAccumulateConstantOffsets(F.getParent()->getDataLayout(), sum, true) != F.getArg(0)) return false;
  offset = sum.getSExtValue();
  return true;
}
// Every slot is loaded once, in the entry block.
void hoist_slots(llvm::Function& F) {
  std::map<std::pair<int64_t, llvm::Type*>, llvm::LoadInst*> known;
  std::vector<llvm::LoadInst*> loads;
  for (llvm::Instruction& I : llvm::instructions(F))
    if (auto* l = llvm::dyn_cast<llvm::LoadInst>(&I)) loads.push_back(l);
  llvm::IRBuilder<> entry(&*F.getEntryBlock().getFirstInsertionPt());
  for (llvm::LoadInst* l : loads) {
    int64_t offset;
    if (!parameter_offset(F, l->getPointerOperand(), offset)) continue;
    llvm::LoadInst*& one = known[{offset, l->getType()}];
    if (!one) {
      one = entry.CreateAlignedLoad(l->getType(), entry.CreateConstGEP1_64(entry.getInt8Ty(), F.getArg(0), uint64_t(offset)), l->getAlign());
      one->copyMetadata(*l);
    }
    l->replaceAllUsesWith(one);
    l->eraseFromParent();
  }
}
}  // namespace

Corpus::Corpus() : p_(new Impl) {}
Corpus::Corpus(const std::string& file) : p_(new Impl) {
  std::ifstream in(path_of(file + ".ll"));
  if (!in) missing(file + ".ll");
  std::stringstream all;
  all << in.rdbuf();
  p_->text = all.str();
  replace_all(p_->text, "call void @gw.barrier()", "call void @gw.barrier(ptr %shared)");
  replace_all(p_->text, "declare void @gw.barrier()", "declare void @gw.barrier(ptr)");
  p_->module = parse_ir(p_->text, p_->context);
  for (llvm::Function& f : *p_->module)
    if (!f.isDeclaration()) hoist_slots(f);
}
Corpus::~Corpus() = default;
const llvm::Function* Corpus::function(const std::string& kernel) const { return p_->module->getFunction(kernel); }

KernelInfo Corpus::info(const Case& c) const {
  const llvm::Function& F = *function(c.kernel);
  KernelInfo k;
  k.name = c.kernel;
  uint32_t used = 0;
  for (const Argument& a : c.arguments) {
    const uint32_t bytes = a.is_array() || a.kind == 'L' || a.kind == 'D' ? 8 : 4;
    used = (used + bytes - 1) / bytes * bytes;
    k.params.push_back({used, bytes, bytes, a.is_array() ? ParamKind::Pointer : a.kind == 'F' || a.kind == 'D' ? ParamKind::Float : ParamKind::Int});
    used += bytes;
  }
  k.param_bytes = used;
  for (const llvm::Instruction& I : llvm::instructions(F)) {
    int64_t offset;
    if (const auto* l = llvm::dyn_cast<llvm::LoadInst>(&I); l && parameter_offset(F, l->getPointerOperand(), offset)) {
      for (size_t i = 0; i < k.params.size(); i++)
        if (int64_t(k.params[i].offset) == offset) k.slots.push_back({Slot::Param, k.params[i].kind, uint8_t(k.params[i].size), uint16_t(i), uint32_t(offset)});
    }
    if (const auto* call = llvm::dyn_cast<llvm::CallInst>(&I); call && call->getCalledFunction())
      k.uses_barrier |= ir::parse(call->getCalledFunction()->getName()).id == ir::Intr::Barrier;
    k.uses_atomics |= llvm::isa<llvm::AtomicRMWInst>(I) || llvm::isa<llvm::AtomicCmpXchgInst>(I);
  }
  std::sort(k.slots.begin(), k.slots.end(), [](const Slot& a, const Slot& b) { return a.offset < b.offset; });
  k.slots.erase(std::unique(k.slots.begin(), k.slots.end()), k.slots.end());
  k.uses_shared = !F.getArg(1)->use_empty();
  return k;
}

void Corpus::run_plain(const std::string& kernel, const GwLaunch& launch) {
  if (!p_->jit) {
    p_->jit = std::make_unique<MiniJit>();
    const auto define = [&](const char* name, auto* f) { p_->jit->define(name, reinterpret_cast<const void*>(f)); };
    define("gw.tid.x", tid<0>), define("gw.tid.y", tid<1>), define("gw.tid.z", tid<2>);
    define("gw.ntid.x", ntid<0>), define("gw.ntid.y", ntid<1>), define("gw.ntid.z", ntid<2>);
    define("gw.ctaid.x", ctaid<0>), define("gw.ctaid.y", ctaid<1>), define("gw.ctaid.z", ctaid<2>);
    define("gw.nctaid.x", nctaid<0>), define("gw.nctaid.y", nctaid<1>), define("gw.nctaid.z", nctaid<2>);
    define("gw.barrier", barrier);
    define("gw.fmin.f32", ptx_min), define("gw.fmax.f32", ptx_max);
    float (*const sine)(float) = std::sin, (*const cosine)(float) = std::cos, (*const exponential)(float) = std::exp, (*const logarithm)(float) = std::log;
    define("__gw_sinf", sine), define("__gw_cosf", cosine), define("__gw_expf", exponential), define("__gw_logf", logarithm);
    static const float kLiteral[3] = {0.25f, 0.5f, 0.25f};
    define("__const_$_w_lit3_$_g", kLiteral);
    auto context = std::make_unique<llvm::LLVMContext>();
    auto module = parse_ir(p_->text, *context);
    if (p_->metered) {
      define("burn", burn);
      const llvm::FunctionCallee callee = module->getOrInsertFunction("burn", llvm::Type::getVoidTy(*context));
      for (llvm::Function& f : *module)
        for (llvm::BasicBlock& b : f) llvm::IRBuilder<>(&*b.getFirstInsertionPt()).CreateCall(callee);
    }
    p_->jit->add(std::move(module), std::move(context));
  }
  const auto fn = p_->jit->fn<KernelFn>(kernel.c_str());
  if (!fn) std::abort();
  const bool has_barrier = std::any_of(llvm::inst_begin(function(kernel)), llvm::inst_end(function(kernel)), [](const llvm::Instruction& I) {
    const auto* call = llvm::dyn_cast<llvm::CallInst>(&I);
    return call && call->getCalledFunction() && call->getCalledFunction()->getName() == "gw.barrier";
  });
  char* const shared = reinterpret_cast<char*>((reinterpret_cast<uintptr_t>(p_->shared.data()) + 63) & ~uintptr_t(63));
  const auto split = [](uint64_t linear, const uint32_t* extent, uint32_t* at) {
    at[0] = uint32_t(linear % extent[0]), at[1] = uint32_t(linear / extent[0] % extent[1]), at[2] = uint32_t(linear / extent[0] / extent[1]);
  };
  std::copy_n(launch.block, 3, here.ntid);
  std::copy_n(launch.grid, 3, here.nctaid);
  for (uint64_t b = 0; b < launch.nblocks; b++) {
    split(b, launch.grid, here.ctaid);
    if (!has_barrier) {
      for (uint32_t t = 0; t < launch.threads_per_block; t++) {
        split(t, launch.block, here.tid);
        fn(launch.params, shared);
      }
      continue;
    }
    constexpr size_t kStack = 64 * 1024;
    start = {fn, launch.params, shared};
    if (fibers.size() < launch.threads_per_block) fibers.resize(launch.threads_per_block);
    for (uint32_t t = 0; t < launch.threads_per_block; t++) {
      Fiber& f = fibers[t];
      if (!f.stack) f.stack.reset(new char[kStack]);
      f.done = false;
      getcontext(&f.context);
      f.context.uc_stack = {f.stack.get(), 0, kStack};
      f.context.uc_link = nullptr;
      makecontext(&f.context, fiber_main, 0);
    }
    for (bool any = true; any;) {
      any = false;
      for (running = 0; running < launch.threads_per_block; running++) {
        if (fibers[running].done) continue;
        split(running, launch.block, here.tid);
        swapcontext(&scheduler, &fibers[running].context);
        any |= !fibers[running].done;
      }
    }
  }
}

bool Corpus::try_plain(const std::string& kernel, const GwLaunch& launch) {
  static constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE};
  struct sigaction action{}, before[3];
  action.sa_handler = on_signal;
  action.sa_flags = SA_ONSTACK;
  for (int i = 0; i < 3; i++) sigaction(kSignals[i], &action, &before[i]);
  fuel = 20'000'000;
  volatile bool finished = false;
  if (!sigsetjmp(escape, 1)) {
    run_plain(kernel, launch);
    finished = true;
  }
  for (int i = 0; i < 3; i++) sigaction(kSignals[i], &before[i], nullptr);
  return finished;
}
std::string Corpus::text(const std::string& kernel) const {
  std::string s;
  llvm::raw_string_ostream out(s);
  function(kernel)->print(out);
  return s;
}

}  // namespace gwt
