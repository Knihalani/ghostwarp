#include "aot/compile.h"

#include <llvm/AsmParser/Parser.h>
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>

#include <algorithm>
#include <memory>
#include <mutex>

#include "aot/direct.h"
#include "jit/canonical.h"
#include "ptx/frontend.h"
#include "reform/reform.h"
#include "vec/vec.h"

namespace gw::aot {
namespace {

// For back ends that leave the limit of the inline entry to the engine. The same number as in jit/engine/kernel.cpp, which gives the reason.
constexpr uint32_t kInlineBudget = 32768;

void start_llvm() {
  static std::once_flag once;
  std::call_once(once, [] {
    LLVMInitializeX86TargetInfo();
    LLVMInitializeX86Target();
    LLVMInitializeX86TargetMC();
    LLVMInitializeX86AsmPrinter();
  });
}

// "Loop not vectorised" is no news for the user, and an error must not end the process, which is what LLVM does with errors that nobody handles. object_code() asks
// for HasErrors afterwards.
struct Quiet : llvm::DiagnosticHandler {
  bool handleDiagnostics(const llvm::DiagnosticInfo&) override { return true; }
};
std::unique_ptr<llvm::LLVMContext> quiet_context() {
  auto c = std::make_unique<llvm::LLVMContext>();
  c->setDiagnosticHandler(std::make_unique<Quiet>());
  return c;
}

// The features of gw_isa_flags() in cmake/GhostwarpHelpers.cmake, one by one: a CPU name would enable instructions that detection does not test.
struct Tuning { const char *cpu, *tune, *features; };
Tuning tuning(Isa isa) {
  constexpr const char* icl = "+avx512vbmi,+avx512vbmi2,+avx512vnni,+avx512bitalg,+avx512vpopcntdq,+avx512ifma,+gfni";
  switch (isa) {
    case Isa::Generic: return {"x86-64-v3", "generic", ""};
    case Isa::Avx2: return {"x86-64-v3", "haswell", ""};
    case Isa::Avx512Base: return {"x86-64-v4", "skylake-avx512", ""};
    case Isa::Avx512: return {"x86-64-v4", "icelake-server", icl};
    case Isa::Amx: return {"x86-64-v4", "sapphirerapids", icl};
  }
  return {"x86-64-v3", "generic", ""};
}

std::unique_ptr<jit::Backend> make_backend(jit::BackendId id) {
  switch (id) {
    case jit::BackendId::Wfv: return vec::make_wfv_backend();
    case jit::BackendId::Reform: return reform::make_reform_backend();
    case jit::BackendId::Scalar: return vec::make_scalar_backend();
    default: return nullptr;         // tier 0 emits code with absolute addresses, the interpreter emits none
  }
}

}  // namespace

std::unique_ptr<llvm::TargetMachine> target_machine(const Target& t) {
  start_llvm();
  const Tuning x = tuning(t.isa);
  std::string error, features = x.features;
  auto add = [&](const char* f) { features += features.empty() ? f : std::string(",") + f; };
  if (t.fp16) add("+avx512fp16");
  if (t.bf16 || t.isa == Isa::Amx) add("+avx512bf16");
  if (t.isa == Isa::Amx) add("+amx-tile,+amx-int8,+amx-bf16");
  const char* triple = "x86_64-unknown-linux-gnu";
  const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, error);
  if (!target) return nullptr;
  llvm::TargetOptions options;
  options.AllowFPOpFusion = llvm::FPOpFusion::Standard;  // fuse only where the IR carries `contract`
  return std::unique_ptr<llvm::TargetMachine>(
      target->createTargetMachine(triple, x.cpu, features, options, llvm::Reloc::PIC_, llvm::CodeModel::Small, llvm::CodeGenOptLevel::Default));
}

Expected<std::string> object_code(llvm::Module& m, const Target& t, int effort) {
  auto tm = target_machine(t);
  if (!tm) return Error{GW_ERROR_NOT_SUPPORTED, "LLVM has no x86-64 back end"};
  tm->setOptLevel(effort >= 3 ? llvm::CodeGenOptLevel::Aggressive : effort == 0 ? llvm::CodeGenOptLevel::Less : llvm::CodeGenOptLevel::Default);
  m.setTargetTriple(tm->getTargetTriple().str());
  m.setDataLayout(tm->createDataLayout());
  m.setPICLevel(llvm::PICLevel::BigPIC);
  for (llvm::Function& f : m) {
    if (f.isDeclaration()) continue;
    f.addFnAttr("target-cpu", tm->getTargetCPU());
    f.addFnAttr("tune-cpu", tuning(t.isa).tune);
    if (!tm->getTargetFeatureString().empty()) f.addFnAttr("target-features", tm->getTargetFeatureString());
    f.removeFnAttr(llvm::Attribute::UWTable);
  }
  std::string why;
  llvm::raw_string_ostream text(why);
  if (llvm::verifyModule(m, &text)) return Error{GW_ERROR_COMPILE, "invalid IR: " + text.str().substr(0, text.str().find('\n'))};
  {
    llvm::LoopAnalysisManager lam;
    llvm::FunctionAnalysisManager fam;
    llvm::CGSCCAnalysisManager cam;
    llvm::ModuleAnalysisManager mam;
    llvm::PipelineTuningOptions o;
    o.LoopVectorization = o.SLPVectorization = o.LoopInterleaving = o.LoopUnrolling = true;
    llvm::PassBuilder pb(tm.get(), o);
    pb.registerModuleAnalyses(mam);
    pb.registerCGSCCAnalyses(cam);
    pb.registerFunctionAnalyses(fam);
    pb.registerLoopAnalyses(lam);
    pb.crossRegisterProxies(lam, fam, cam, mam);
    pb.buildPerModuleDefaultPipeline(effort >= 2 ? llvm::OptimizationLevel::O3 : llvm::OptimizationLevel::O1).run(m, mam);
  }
  llvm::SmallString<0> object;
  llvm::raw_svector_ostream out(object);
  llvm::legacy::PassManager codegen;
  if (tm->addPassesToEmitFile(codegen, out, nullptr, llvm::CodeGenFileType::ObjectFile)) return Error{GW_ERROR_COMPILE, "no object emitter"};
  codegen.run(m);
  if (const auto* d = m.getContext().getDiagHandlerPtr(); d && d->HasErrors) return Error{GW_ERROR_COMPILE, "code generation failed"};
  return std::string(object.data(), object.size());
}

Expected<CanonicalKernel> canonical_from_ir(std::string_view text, KernelInfo info) {
  auto ctx = quiet_context();
  llvm::SMDiagnostic diag;
  auto m = llvm::parseAssemblyString(llvm::StringRef(text.data(), text.size()), diag, *ctx);
  if (!m) return Error{GW_ERROR_COMPILE, "line " + std::to_string(diag.getLineNo()) + ": " + diag.getMessage().str()};
  const llvm::Function* f = m->getFunction(info.name);
  if (!f) return Error{GW_ERROR_NOT_FOUND, "no function " + info.name};
  CanonicalKernel k;
  k.summary = analysis::summarise(*f, info);
  llvm::raw_string_ostream out(k.bitcode);
  llvm::WriteBitcodeToFile(*m, out);
  out.flush();
  k.info = std::move(info);
  k.content = kernel_content(k.bitcode, k.info.contracted);
  return k;
}

Expected<CanonicalProgram> canonical_from_ptx(std::span<const std::string_view> texts, uint32_t contract) {
  auto src = ptx::Source::parse(texts);
  if (!src.ok()) return src.error();
  CanonicalProgram p;
  p.source = (*src)->hash();
  p.info.contract = contract & GW_CONTRACT_FMA;
  for (const ptx::GlobalVar& g : (*src)->globals()) {
    ProgramInfo::Variable v{g.name, g.size, g.align, g.is_const, g.is_managed, g.init, {}};
    for (const auto& r : g.relocs) v.relocs.push_back({r.offset, r.symbol, r.addend, r.is_function ? (*src)->function_token(r.symbol) : 0});
    p.info.variables.push_back(std::move(v));
  }
  for (const std::string& name : (*src)->kernels()) {
    p.info.kernels.push_back(name);
    auto ctx = quiet_context();
    auto lowered = ptx::lower(**src, name, *ctx, {.contract = (contract & GW_CONTRACT_FMA) != 0});
    if (!lowered.ok()) { p.refused.push_back({lowered.code(), name + ": " + lowered.error().detail}); continue; }
    auto f = jit::canonicalise(*lowered->module, &lowered->info);
    if (!f.ok()) { p.refused.push_back({f.code(), name + ": " + f.error().detail}); continue; }
    CanonicalKernel k;
    k.summary = analysis::summarise(**f, lowered->info);
    llvm::raw_string_ostream out(k.bitcode);
    llvm::WriteBitcodeToFile(*lowered->module, out);
    out.flush();
    k.info = std::move(lowered->info);
    k.content = kernel_content(k.bitcode, k.info.contracted);
    p.kernels.push_back(std::move(k));
  }
  return p;
}

Expected<ObjectVariant> compile_variant(const CanonicalKernel& k, const jit::Backend& backend, const jit::CompileSpec& spec, std::string symbol_prefix) {
  const Target target{spec.isa, spec.fp16, spec.bf16};
  auto tm = target_machine(target);
  auto ctx = quiet_context();
  auto m = llvm::parseBitcodeFile(llvm::MemoryBufferRef(k.bitcode, k.info.name), *ctx);
  if (!m) return Error{GW_ERROR_COMPILE, llvm::toString(m.takeError())};
  jit::BackendInput in;
  in.module = std::move(*m);
  in.module->setTargetTriple(tm->getTargetTriple().str());
  in.module->setDataLayout(tm->createDataLayout());
  in.kernel = in.module->getFunction(k.info.name);
  in.ctx = ctx.get();
  in.info = &k.info;
  in.summary = &k.summary;
  in.tm = tm.get();
  in.symbol_prefix = std::move(symbol_prefix);
  in.resolve = [](std::string_view) -> void* { return nullptr; };  // no addresses at build time
  auto emitted = backend.emit(std::move(in), spec);
  if (!emitted.ok()) return emitted.error();
  if (!emitted->module) return unsupported("the back end produced code with absolute addresses");
  auto object = object_code(*emitted->module, target, spec.effort);
  emitted->module.reset();           // before its context
  if (!object.ok()) return object.error();
  ObjectVariant v;
  v.object = std::move(*object);
  v.input.spec = spec;
  v.input.key = spec.key();
  v.input.traits = std::move(emitted->traits);
  v.input.entry[kEntryBlocks] = emitted->blocks;
  v.input.entry[kEntryBox] = emitted->box;
  v.input.entry[kEntryInline] = emitted->inlined;
  v.input.entry[kEntryThreads] = emitted->threads;
  v.input.entry[kEntryLogBlocks] = emitted->log_blocks;
  return v;
}

Expected<std::string> variant_image(CanonicalKernel k, jit::BackendId id, const jit::CompileSpec& spec) {
  {
    auto ctx = quiet_context();
    auto m = llvm::parseBitcodeFile(llvm::MemoryBufferRef(k.bitcode, k.info.name), *ctx);
    if (!m) return Error{GW_ERROR_COMPILE, llvm::toString(m.takeError())};
    const llvm::Function* f = (*m)->getFunction(k.info.name);
    if (!f || f->isDeclaration()) return Error{GW_ERROR_NOT_FOUND, "no function " + k.info.name};
    k.summary = analysis::summarise(*f, k.info);
  }
  std::unique_ptr<jit::Backend> backends[2] = {id == jit::BackendId::Scalar ? make_direct_backend() : nullptr, make_backend(id)};
  Error why{GW_ERROR_NOT_SUPPORTED, "no such back end"};
  for (const auto& b : backends) {
    if (!b) continue;
    auto v = compile_variant(k, *b, spec, "gw_");
    if (!v.ok()) { why = v.error(); continue; }
    LinkInput link;
    std::vector<int64_t> summary;
    analysis::encode(k.summary, &summary);
    link.source = k.content;
    link.kernels.push_back({k.info, std::move(summary), k.content});
    link.objects.push_back(v->object);
    link.variants.push_back(v->input);
    return link_image(link);
  }
  return why;
}

std::vector<Shape> shapes_from_profile(const Profile& profile, const CanonicalProgram& p) {
  std::vector<Shape> v;
  for (const LaunchRecord& r : profile.records()) {
    if (!worth_specialising(r)) continue;
    for (const CanonicalKernel& k : p.kernels) {
      if (k.content != r.kernel) continue;
      Specialisation s = specialise(r, k.info);
      v.push_back({k.info.name, s.grid, s.block, std::move(s.guards)});
    }
  }
  return v;
}

Expected<std::string> build_image(const CanonicalProgram& p, const BuildOptions& o, std::vector<std::string>* notes) {
  auto note = [&](std::string s) { if (notes) notes->push_back(std::move(s)); };
  std::vector<Target> targets = o.targets;
  if (targets.empty()) {
    targets = {{Isa::Avx2}, {Isa::Avx512Base}};
    if (const Target host{isa(), use_fp16(), use_bf16()}; host.isa > Isa::Avx512Base) targets.push_back(host);
  }
  LinkInput link;
  link.source = p.source;
  link.program = &p.info;
  for (const CanonicalKernel& k : p.kernels) {
    std::vector<int64_t> summary;
    analysis::encode(k.summary, &summary);
    link.kernels.push_back({k.info, std::move(summary), k.content});
  }
  std::vector<ObjectVariant> built;
  std::vector<std::unique_ptr<jit::Backend>> backends;
  backends.push_back(make_backend(jit::BackendId::Wfv));
  backends.push_back(make_direct_backend());
  backends.push_back(make_backend(jit::BackendId::Scalar));
  // Target by target, so that the pages of one instruction set lie together and a process touches no others.
  for (const Target& t : targets) {
    for (size_t i = 0; i < p.kernels.size(); i++) {
      const CanonicalKernel& k = p.kernels[i];
      std::vector<Shape> shapes{Shape{}};
      for (const Shape& s : o.shapes) if (s.kernel.empty() || s.kernel == k.info.name) shapes.push_back(s);
      for (const Shape& shape : shapes) {
        std::string why = "no back end proposes itself";
        bool done = false;
        for (const auto& b : backends) {
          if (done) break;
          // Nobody knows the values of the module's variables yet. Back ends may read those that the slots describe: let them see zeros, like the parameters.
          uint64_t extent = 0;
          for (const Slot& s : k.info.slots) if (s.source == Slot::Const) extent = std::max<uint64_t>(extent, s.offset + uint64_t(s.size));
          const std::vector<char> zeros(extent + 64, 0);
          const auto at = reinterpret_cast<uintptr_t>(zeros.data());
          const std::vector<Range> globals(k.info.globals.size(), Range{at, at + zeros.size()});
          std::vector<char> params(k.info.param_bytes + 64, 0);
          GwLaunch launch;
          launch.params = params.data();
          for (int a = 0; a < 3; a++) {
            launch.grid[a] = shape.grid[a] ? shape.grid[a] : a == 0 ? 1024 : 1;
            launch.block[a] = shape.block[a] ? shape.block[a] : a == 0 ? 256 : 1;
          }
          launch.nblocks = uint64_t(launch.grid[0]) * launch.grid[1] * launch.grid[2];
          launch.threads_per_block = launch.block[0] * launch.block[1] * launch.block[2];
          auto proposals = b->propose(k.info, k.summary, launch, globals, o.entries, o.contract & jit::kCodeContract);
          std::stable_sort(proposals.begin(), proposals.end(), [](const auto& x, const auto& y) { return x.cost < y.cost; });
          for (jit::Proposal& q : proposals) {
            q.spec.isa = std::min(q.spec.isa, t.isa);
            q.spec.fp16 = t.fp16;
            q.spec.bf16 = t.bf16;
            q.spec.grid = shape.grid;
            if (q.spec.entries & jit::kInline && !q.spec.inline_budget) q.spec.inline_budget = kInlineBudget;
            if (q.spec.block == Dim3{0, 0, 0} || shape.block.x) q.spec.block = shape.block;
            else if (!shape.block.x) continue;  // fixed to a block that nobody asked for
            q.spec.guards.insert(q.spec.guards.end(), shape.guards.begin(), shape.guards.end());
            auto v = compile_variant(k, *b, q.spec, "gw" + std::to_string(built.size()) + "_");
            if (!v.ok()) { why = v.error().detail; continue; }
            v->input.kernel = uint32_t(i);
            v->input.cost = float(q.cost);
            built.push_back(std::move(*v));
            done = true;
            break;
          }
        }
        if (!done) note(k.info.name + " (" + isa_name(t.isa) + "): " + why);
      }
    }
  }
  for (const Error& e : p.refused) note(e.detail);
  for (const ObjectVariant& v : built) { link.objects.push_back(v.object); link.variants.push_back(v.input); }
  return link_image(link);
}

}  // namespace gw::aot
