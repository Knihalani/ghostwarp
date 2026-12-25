#include "jit/engine/compiler.h"

#include <immintrin.h>
#include <link.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/ExecutionEngine/JITLink/JITLinkMemoryManager.h>
#include <llvm/ExecutionEngine/Orc/Core.h>
#include <llvm/ExecutionEngine/Orc/ObjectLinkingLayer.h>
#include <llvm/ExecutionEngine/Orc/TaskDispatch.h>
#include <llvm/IR/DiagnosticInfo.h>
#include <llvm/IR/DiagnosticPrinter.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PassInstrumentation.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Object/ObjectFile.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/SmallVectorMemoryBuffer.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/Transforms/IPO/AlwaysInliner.h>
#include <llvm/Transforms/IPO/GlobalDCE.h>
#include <llvm/Transforms/InstCombine/InstCombine.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/EarlyCSE.h>
#include <llvm/Transforms/Scalar/LICM.h>
#include <llvm/Transforms/Scalar/LoopPassManager.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/Cloning.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>

#include "base/abi.h"
#include "base/env.h"
#include "jit/canon/scattered.h"
#include "jit/canonical.h"
#include "mathlib/mathlib.h"

namespace gw::jit {
using namespace llvm;

namespace {

const char* target_cpu(Isa isa) { return isa >= Isa::Avx512Base ? "x86-64-v4" : "x86-64-v3"; }  // the engine itself needs v3
std::string target_features(const CodeTarget& t) {
  // The features of x86-64-v3 are listed by name because expand_arithmetic_intrinsics() and back ends look here, not at the CPU name.
  std::string s = "+avx2,+fma,+f16c,+bmi,+bmi2,+lzcnt,+popcnt";
  if (t.isa >= Isa::Avx512Base) s += ",+avx512f,+avx512cd,+avx512bw,+avx512dq,+avx512vl,+evex512";
  if (t.isa >= Isa::Avx512) s += ",+avx512vbmi,+avx512vbmi2,+avx512vnni,+avx512bitalg,+avx512vpopcntdq,+avx512ifma,+gfni";
  if (t.isa >= Isa::Amx) s += ",+amx-tile,+amx-int8,+amx-bf16";
  if (t.bf16) s += ",+avx512bf16";
  if (t.fp16) s += ",+avx512fp16";
  return s;
}

const Target& host_target() {
  static const Target* t = [] {
    InitializeNativeTarget();
    InitializeNativeTargetAsmPrinter();
    InitializeNativeTargetAsmParser();
    std::string why;
    const Target* found = TargetRegistry::lookupTarget(sys::getProcessTriple(), why);
    GW_CHECK_INTERNAL(found);
    return found;
  }();
  return *t;
}

// Every function gets the same target, or LLVM refuses to inline one into the other.
void set_target(Module& m, const CodeTarget& t, bool flush_denormals) {
  static const std::string tune = sys::getHostCPUName().str();
  const std::string features = target_features(t);
  const char* width = t.isa >= Isa::Avx512Base ? "512" : "256";
  for (Function& f : m) {
    if (f.isDeclaration()) {
      f.setDSOLocal(false);  // it may be further away than 2 GB
      continue;
    }
    if (f.hasLocalLinkage() || !f.hasDefaultVisibility()) f.setDSOLocal(true);  // Function::copyAttributesFrom forgets it, and the verifier insists
    f.addFnAttr("target-cpu", target_cpu(t.isa));
    f.addFnAttr("target-features", features);
    f.addFnAttr("tune-cpu", tune);
    f.addFnAttr("prefer-vector-width", width);
    f.addFnAttr("min-legal-vector-width", width);
    f.addFnAttr("no-trapping-math", "true");
    if (flush_denormals) f.addFnAttr("denormal-fp-math-f32", "preserve-sign,preserve-sign");
    f.setDoesNotThrow();
  }
  for (GlobalVariable& g : m.globals()) if (g.isDeclaration()) g.setDSOLocal(false);
}

void optimise(Module& m, TargetMachine& tm, unsigned effort) {
  PipelineTuningOptions tuning;
  tuning.LoopVectorization = tuning.LoopInterleaving = false;  // the back ends have done that
  tuning.SLPVectorization = false;
  tuning.LoopUnrolling = effort >= 2;
  LoopAnalysisManager lam;
  FunctionAnalysisManager fam;
  CGSCCAnalysisManager cam;
  ModuleAnalysisManager mam;
  // Its value ranges grow step by step, and each step visits all users again: x = (x >> 1) + (x >> 2) + c, unrolled 26 times, took more than five seconds. There
  // is nothing to propagate between the functions of a module with one kernel, and constants inside it are found by SCCP, which does without ranges.
  PassInstrumentationCallbacks callbacks;
  callbacks.registerShouldRunOptionalPassCallback([](StringRef pass, Any) { return pass != "IPSCCPPass"; });
  PassBuilder pb(&tm, tuning, std::nullopt, &callbacks);
  pb.registerModuleAnalyses(mam);
  pb.registerCGSCCAnalyses(cam);
  pb.registerFunctionAnalyses(fam);
  pb.registerLoopAnalyses(lam);
  pb.crossRegisterProxies(lam, fam, cam, mam);
  ModulePassManager mpm;
  mpm.addPass(AlwaysInlinerPass());
  if (effort == 0) {
    // Remove what is obviously redundant; everything else would cost more time than it saves.
    FunctionPassManager fpm;
    fpm.addPass(SROAPass(SROAOptions::ModifyCFG));
    fpm.addPass(EarlyCSEPass(true));
    fpm.addPass(InstCombinePass());
    fpm.addPass(SimplifyCFGPass());
    fpm.addPass(createFunctionToLoopPassAdaptor(LICMPass(LICMOptions()), /*UseMemorySSA=*/true));
    fpm.addPass(EarlyCSEPass());
    fpm.addPass(ADCEPass());
    mpm.addPass(createModuleToFunctionPassAdaptor(std::move(fpm)));
    mpm.addPass(GlobalDCEPass());
  } else {
    mpm.addPass(pb.buildPerModuleDefaultPipeline(effort == 1 ? OptimizationLevel::O1 : effort == 2 ? OptimizationLevel::O2 : OptimizationLevel::O3));
  }
  mpm.run(m, mam);
}

class Diagnostics : public DiagnosticHandler {
 public:
  explicit Diagnostics(std::string* text) : text_(text) {}
  bool handleDiagnostics(const DiagnosticInfo& d) override {
    if (d.getSeverity() != DS_Error) return true;  // remarks and warnings are nobody's business
    raw_string_ostream os(*text_);
    DiagnosticPrinterRawOStream printer(os);
    if (!text_->empty()) os << "; ";
    d.print(printer);
    return true;
  }

 private:
  std::string* text_;
};

// f64 to f16 in one rounding. LLVM calls the first when there is no AVX512-FP16.
uint16_t f64_to_f16(double d) {
  float f = float(d);
  // Rounding to odd in the wider format makes the second rounding harmless.
  if (double(f) != d && d == d) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    if (std::fabs(double(f)) > std::fabs(d)) bits--;
    bits |= 1;
    std::memcpy(&f, &bits, 4);
  }
  return uint16_t(_mm_extract_epi16(_mm_cvtps_ph(_mm_set_ss(f), _MM_FROUND_TO_NEAREST_INT), 0));
}
__m128 truncdfhf2(double d) { return _mm_castsi128_ps(_mm_cvtsi32_si128(f64_to_f16(d))); }  // f16 values are returned in xmm0

using U128 = unsigned __int128;
using I128 = __int128;
U128 udivti3(U128 a, U128 b) { return a / b; }
U128 umodti3(U128 a, U128 b) { return a % b; }
I128 divti3(I128 a, I128 b) { return a / b; }
I128 modti3(I128 a, I128 b) { return a % b; }

struct Named { const char* name; void* address; };
template <class F> void* address_of(F* f) { return reinterpret_cast<void*>(f); }

}  // namespace

void* runtime_symbol(std::string_view name) {
  static const Named kRuntime[] = {
      {"gw_rt_trap", address_of(gw_rt_trap)},       {"gw_rt_assert", address_of(gw_rt_assert)},   {"gw_rt_spin", address_of(gw_rt_spin)},
      {"gw_rt_vprintf", address_of(gw_rt_vprintf)}, {"gw_rt_malloc", address_of(gw_rt_malloc)},   {"gw_rt_free", address_of(gw_rt_free)},
      {"gw_rt_clock64", address_of(gw_rt_clock64)}, {"gw_rt_globaltimer", address_of(gw_rt_globaltimer)},
      {"memcpy", address_of(std::memcpy)},          {"memmove", address_of(std::memmove)},        {"memset", address_of(std::memset)},
      {"fmod", address_of<double(double, double)>(std::fmod)}, {"fmodf", address_of(fmodf)},      {"__truncdfhf2", address_of(truncdfhf2)},
      {"__udivti3", address_of(udivti3)},           {"__umodti3", address_of(umodti3)},           {"__divti3", address_of(divti3)}, {"__modti3", address_of(modti3)},
  };
  for (const Named& n : kRuntime) if (name == n.name) return n.address;
  for (const mathlib::Symbol& s : mathlib::symbols()) if (name == s.name) return s.address;
  return nullptr;
}

TargetMachine& target_machine(const CodeTarget& t) {
  struct Entry { CodeTarget target; std::unique_ptr<TargetMachine> tm; };
  static thread_local std::vector<Entry> machines;
  for (Entry& e : machines) if (e.target == t) return *e.tm;
  TargetOptions options;
  options.NoTrappingFPMath = true;
  const CodeGenOptLevel level = t.effort == 0 ? CodeGenOptLevel::Less : t.effort == 1 ? CodeGenOptLevel::Default : CodeGenOptLevel::Aggressive;
  // Position independent, small code model: symbols of the process are reached through a table, wherever they are.
  std::unique_ptr<TargetMachine> tm(host_target().createTargetMachine(sys::getProcessTriple(), target_cpu(t.isa), target_features(t), options, Reloc::PIC_,
                                                                      CodeModel::Small, level, /*JIT=*/true));
  machines.push_back({t, std::move(tm)});
  return *machines.back().tm;
}

void set_host_layout(Module& m) {
  TargetMachine& tm = target_machine({});
  m.setTargetTriple(tm.getTargetTriple().str());
  m.setDataLayout(tm.createDataLayout());
}

void collect_diagnostics(LLVMContext& ctx, std::string* text) { ctx.setDiagnosticHandler(std::make_unique<Diagnostics>(text)); }

Expected<std::string> compile_object(Module& m, const CodeTarget& target, bool flush_denormals, const std::string& dump) {
  const uint64_t start = now_ns();
  // The caller may have a handler of its own, which must come back.
  std::string problems;
  LLVMContext& ctx = m.getContext();
  struct Restore {
    LLVMContext& ctx;
    std::unique_ptr<DiagnosticHandler> old;
    ~Restore() { ctx.setDiagnosticHandler(std::move(old)); }
  } restore{ctx, ctx.getDiagnosticHandler()};
  collect_diagnostics(ctx, &problems);

  TargetMachine& tm = target_machine(target);
  m.setTargetTriple(tm.getTargetTriple().str());
  m.setDataLayout(tm.createDataLayout());
  set_target(m, target, flush_denormals);
  expand_arithmetic_intrinsics(m);
  for (Function& f : make_early_inc_range(m)) if (f.isDeclaration() && f.use_empty()) f.eraseFromParent();
  const bool calls_math = any_of(m, [](const Function& f) { return f.isDeclaration() && !f.isIntrinsic() && !runtime_symbol({f.getName().data(), f.getName().size()}); });
  if (calls_math) {
    if (gwResult r = mathlib::link(m, target.isa); r != GW_OK) return Error{r, "math library: " + std::string(error_detail())};
  }
  set_target(m, target, flush_denormals);  // for the functions that were just added
  raw_string_ostream os(problems);
  if (verifyModule(m, &os)) return Error{GW_ERROR_COMPILE, "back end produced invalid IR: " + os.str()};
  if (!dump.empty()) dump_module(dump + ".ll", m);

  const uint64_t prepared = now_ns();
  optimise(m, tm, target.effort);
  define_scattered_addresses(m);
  const uint64_t optimised = now_ns();
  if (!dump.empty()) {
    dump_module(dump + ".opt.ll", m);
    std::unique_ptr<Module> copy = CloneModule(m);
    SmallVector<char, 0> text;
    raw_svector_ostream text_os(text);
    legacy::PassManager printer;
    if (!tm.addPassesToEmitFile(printer, text_os, nullptr, CodeGenFileType::AssemblyFile)) printer.run(*copy);
    dump_text(dump + ".s", {text.data(), text.size()});
  }
  SmallVector<char, 0> object;
  raw_svector_ostream object_os(object);
  legacy::PassManager codegen;
  if (tm.addPassesToEmitFile(codegen, object_os, nullptr, CodeGenFileType::ObjectFile)) return Error{GW_ERROR_COMPILE, "this target cannot emit objects"};
  codegen.run(m);
  if (!os.str().empty()) return Error{GW_ERROR_COMPILE, "LLVM: " + problems};
  auto ms = [](uint64_t from, uint64_t to) { return double(to - from) * 1e-6; };
  log(3, "compile: %.2f ms to prepare, %.2f to optimise, %.2f to generate code", ms(start, prepared), ms(prepared, optimised), ms(optimised, now_ns()));
  return std::string(object.data(), object.size());
}

// --- linking

namespace {

// One ORC session for all code. If linking ever crashes, its locks may be held for ever: then a new session takes over and the old one is leaked, together with
// everything it holds.
struct Session {
  Session()
      : es(cantFail(orc::SelfExecutorProcessControl::Create(nullptr, std::make_unique<orc::InPlaceTaskDispatcher>()))), layer(es) {
    es.setErrorReporter([](llvm::Error e) { log(2, "link: %s", toString(std::move(e)).c_str()); });
  }
  orc::ExecutionSession es;
  orc::ObjectLinkingLayer layer;
  std::atomic<uint64_t> serial{0};
};
std::mutex g_session_mutex;
std::shared_ptr<Session>* g_session = nullptr;  // never destroyed: code may run until the process ends
std::shared_ptr<Session> session() {
  std::lock_guard lock(g_session_mutex);
  if (!g_session) g_session = new std::shared_ptr<Session>(std::make_shared<Session>());
  return *g_session;
}

struct OrcCode final : LoadedCode {
  std::shared_ptr<Session> owner;
  orc::JITDylib* dylib = nullptr;
  ~OrcCode() override {
    if (dylib) consumeError(owner->es.removeJITDylib(*dylib));
  }
};

llvm::Error link_object(Session& s, OrcCode& code, StringRef object, std::span<const std::string> symbols, const Resolve& resolve) {
  auto buffer = std::make_unique<SmallVectorMemoryBuffer>(SmallVector<char, 0>(object.begin(), object.end()), "kernel", false);
  auto file = object::ObjectFile::createObjectFile(buffer->getMemBufferRef());
  if (!file) return file.takeError();
  orc::SymbolMap externals;
  std::vector<std::string> defined;  // copies: the buffer goes away when it has been linked
  for (const object::SymbolRef& symbol : (*file)->symbols()) {
    auto flags = symbol.getFlags();
    auto name = symbol.getName();
    if (!flags) return flags.takeError();
    if (!name) return name.takeError();
    if (*flags & object::SymbolRef::SF_FormatSpecific) continue;
    if (!(*flags & object::SymbolRef::SF_Undefined)) {
      if (*flags & object::SymbolRef::SF_Global) defined.push_back(name->str());
      continue;
    }
    if (name->empty() || *name == "_GLOBAL_OFFSET_TABLE_") continue;
    void* address = resolve({name->data(), name->size()});
    if (!address) return createStringError(inconvertibleErrorCode(), "undefined symbol " + *name);
    externals[s.es.intern(*name)] = {orc::ExecutorAddr::fromPtr(address), JITSymbolFlags::Exported};
  }
  for (const object::SectionRef& section : (*file)->sections()) if (section.isText()) code.code_bytes += section.getSize();

  code.dylib = &s.es.createBareJITDylib("k" + std::to_string(s.serial++));
  if (auto e = code.dylib->define(orc::absoluteSymbols(std::move(externals)))) return e;
  if (auto e = s.layer.add(*code.dylib, std::move(buffer))) return e;
  for (const std::string& name : symbols) {
    void* address = nullptr;
    if (is_contained(defined, name)) {
      auto found = s.es.lookup(ArrayRef<orc::JITDylib*>(&code.dylib, 1), s.es.intern(name));
      if (!found) return found.takeError();
      address = found->getAddress().toPtr<void*>();
    }
    code.symbols.push_back(address);
  }
  return llvm::Error::success();
}

}  // namespace

Expected<std::shared_ptr<LoadedCode>> load_object(std::string_view object, std::span<const std::string> symbols, const Resolve& resolve) {
  auto s = session();
  auto code = std::make_shared<OrcCode>();
  code->owner = s;
  if (auto e = link_object(*s, *code, StringRef(object.data(), object.size()), symbols, resolve)) return Error{GW_ERROR_COMPILE, "link: " + toString(std::move(e))};
  return std::shared_ptr<LoadedCode>(std::move(code));
}

void abandon_session() {
  std::lock_guard lock(g_session_mutex);
  if (g_session) g_session = new std::shared_ptr<Session>(std::make_shared<Session>());
}

// --- identity

uint64_t toolchain_hash() {
  static const uint64_t hash = [] {
    uint64_t h = hash_combine(GW_CODE_ABI, LLVM_VERSION_MAJOR * 10000 + LLVM_VERSION_MINOR * 100 + LLVM_VERSION_PATCH);
    const std::string cpu_model = sys::getHostCPUName().str();
    h = hash_bytes(cpu_model.data(), cpu_model.size(), h);
    // The build id of the binary that contains the engine stands for every pass, back end and math function in it; without one, its size and time.
    struct Found { uint64_t hash = 0; std::string path; } found;
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* out) {
      const auto self = reinterpret_cast<uintptr_t>(&toolchain_hash);
      bool mine = false;
      for (int i = 0; i < info->dlpi_phnum; i++) {
        const auto& p = info->dlpi_phdr[i];
        mine |= p.p_type == PT_LOAD && self - (info->dlpi_addr + p.p_vaddr) < p.p_memsz;
      }
      if (!mine) return 0;
      auto* f = static_cast<Found*>(out);
      f->path = info->dlpi_name && *info->dlpi_name ? info->dlpi_name : "/proc/self/exe";
      for (int i = 0; i < info->dlpi_phnum; i++) {
        const auto& p = info->dlpi_phdr[i];
        if (p.p_type != PT_NOTE) continue;
        const char* at = reinterpret_cast<const char*>(info->dlpi_addr + p.p_vaddr);
        const char* end = at + p.p_memsz;
        while (at + sizeof(ElfW(Nhdr)) <= end) {
          const auto* note = reinterpret_cast<const ElfW(Nhdr)*>(at);
          const char* name = at + sizeof *note;
          const char* description = name + ((note->n_namesz + 3) & ~3u);
          if (note->n_type == NT_GNU_BUILD_ID && note->n_namesz == 4 && !std::memcmp(name, "GNU", 4)) f->hash = hash_bytes(description, note->n_descsz, 1);
          at = description + ((note->n_descsz + 3) & ~3u);
        }
      }
      return 1;
    }, &found);
    struct stat s = {};
    if (!found.hash && !stat(found.path.c_str(), &s)) found.hash = hash_combine(uint64_t(s.st_size), uint64_t(s.st_mtim.tv_sec) * 1000000000u + uint64_t(s.st_mtim.tv_nsec));
    return hash_combine(h, found.hash);
  }();
  return hash;
}

// --- GW_DUMP

void dump_text(const std::string& name, std::string_view text) {
  if (config().dump_dir.empty()) return;
  mkdir(config().dump_dir.c_str(), 0777);
  std::string file = name.substr(0, 180);
  for (char& c : file) if (!isalnum(static_cast<unsigned char>(c)) && !std::strchr("._-+", c)) c = '_';
  const std::string path = config().dump_dir + "/" + file;
  if (std::FILE* f = std::fopen(path.c_str(), "w")) {
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
  }
}
void dump_module(const std::string& name, const Module& m) {
  if (config().dump_dir.empty()) return;
  std::string s;
  raw_string_ostream os(s);
  m.print(os, nullptr);
  dump_text(name, os.str());
}

}  // namespace gw::jit
