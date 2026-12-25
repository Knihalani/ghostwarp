#include "support/mini_jit.h"

#include <llvm/AsmParser/Parser.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>

#include <cstdio>
#include <cstdlib>

namespace gwt {
namespace {
void init_llvm() {
  static const bool once = [] { llvm::InitializeNativeTarget(); llvm::InitializeNativeTargetAsmPrinter(); llvm::InitializeNativeTargetAsmParser(); return true; }();
  (void)once;
}
[[noreturn]] void die(const char* what, llvm::Error e) { llvm::errs() << what << ": " << llvm::toString(std::move(e)) << "\n"; std::abort(); }
llvm::orc::JITTargetMachineBuilder builder() {
  init_llvm();
  auto b = llvm::orc::JITTargetMachineBuilder::detectHost();
  if (!b) die("detectHost", b.takeError());
  b->setCodeGenOptLevel(llvm::CodeGenOptLevel::Default);
  return *b;
}
}  // namespace

std::unique_ptr<llvm::TargetMachine> host_machine() {
  auto b = builder();
  auto tm = b.createTargetMachine();
  if (!tm) die("createTargetMachine", tm.takeError());
  return std::move(*tm);
}

std::unique_ptr<llvm::Module> parse_ir(std::string_view text, llvm::LLVMContext& ctx) {
  llvm::SMDiagnostic diag;
  auto m = llvm::parseAssemblyString(llvm::StringRef(text.data(), text.size()), diag, ctx);
  if (!m) { diag.print("parse_ir", llvm::errs()); std::abort(); }
  auto tm = host_machine();
  m->setTargetTriple(tm->getTargetTriple().str());
  m->setDataLayout(tm->createDataLayout());
  return m;
}

struct MiniJit::Impl { std::unique_ptr<llvm::orc::LLJIT> jit; std::unique_ptr<llvm::TargetMachine> tm; };

MiniJit::MiniJit() : p_(new Impl) {
  p_->tm = host_machine();
  auto j = llvm::orc::LLJITBuilder().setJITTargetMachineBuilder(builder()).create();
  if (!j) die("LLJIT", j.takeError());
  p_->jit = std::move(*j);
  auto g = llvm::orc::DynamicLibrarySearchGenerator::GetForCurrentProcess(p_->jit->getDataLayout().getGlobalPrefix());
  if (!g) die("symbol generator", g.takeError());
  p_->jit->getMainJITDylib().addGenerator(std::move(*g));
}
MiniJit::~MiniJit() = default;

void MiniJit::define(const char* name, const void* address) {
  llvm::orc::SymbolMap m;
  m[p_->jit->mangleAndIntern(name)] = {llvm::orc::ExecutorAddr::fromPtr(address), llvm::JITSymbolFlags::Exported};
  if (auto e = p_->jit->getMainJITDylib().define(llvm::orc::absoluteSymbols(std::move(m)))) die("define", std::move(e));
}

void MiniJit::add(std::unique_ptr<llvm::Module> m, std::unique_ptr<llvm::LLVMContext> ctx, bool optimise) {
  if (llvm::verifyModule(*m, &llvm::errs())) { std::fprintf(stderr, "MiniJit: invalid module\n"); std::abort(); }
  if (optimise) {
    llvm::LoopAnalysisManager lam; llvm::FunctionAnalysisManager fam; llvm::CGSCCAnalysisManager cam; llvm::ModuleAnalysisManager mam;
    llvm::PassBuilder pb(p_->tm.get());
    pb.registerModuleAnalyses(mam); pb.registerCGSCCAnalyses(cam); pb.registerFunctionAnalyses(fam); pb.registerLoopAnalyses(lam);
    pb.crossRegisterProxies(lam, fam, cam, mam);
    pb.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O2).run(*m, mam);
  }
  if (auto e = p_->jit->addIRModule(llvm::orc::ThreadSafeModule(std::move(m), std::move(ctx)))) die("addIRModule", std::move(e));
}

void* MiniJit::lookup(const char* name) {
  auto a = p_->jit->lookup(name);
  if (!a) { llvm::errs() << "MiniJit: " << llvm::toString(a.takeError()) << "\n"; return nullptr; }
  return a->toPtr<void*>();
}

}  // namespace gwt
