// lower_bitcode(): device bitcode to the same canonical form.
//
// The bitcode goes through LLVM's own NVPTX back end, and the PTX that comes out through the front end. That is a detour, but it means that there is one meaning of
// every nvvm intrinsic, address space and calling convention in this engine, and that a kernel computes the same bits whether it arrives as PTX or as bitcode.
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/ErrorHandling.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>

#include <mutex>
#include <stdexcept>

#include "ptx/frontend.h"

namespace gw::ptx {
namespace {

// What the back end cannot translate it reports through report_fatal_error(), which ends the process unless somebody handles it. LLVM is built without
// exception handlers but with unwind tables, so an exception gets out; what the abandoned passes held is leaked.
struct BackendError : std::runtime_error {
  using std::runtime_error::runtime_error;
};
void throw_backend_error(void*, const char* reason, bool) { throw BackendError(reason); }

// The newest target that LLVM 18 knows: code for older GPUs runs on it too.
constexpr const char* kCpu = "sm_90";
constexpr const char* kFeatures = "+ptx83";

const llvm::Target* find_target(const std::string& triple, std::string* why) {
  static const bool initialised = [] {
    LLVMInitializeNVPTXTargetInfo();
    LLVMInitializeNVPTXTarget();
    LLVMInitializeNVPTXTargetMC();
    LLVMInitializeNVPTXAsmPrinter();
    return true;
  }();
  (void)initialised;
  return llvm::TargetRegistry::lookupTarget(triple, *why);
}

// The back end fuses operations that carry `contract`. Whether that may happen is up to the caller, not to the flags clang left behind.
void forbid_contraction(llvm::Module& m) {
  for (llvm::Function& f : m) {
    f.removeFnAttr("unsafe-fp-math");
    for (llvm::Instruction& i : llvm::instructions(f)) {
      if (!llvm::isa<llvm::FPMathOperator>(i)) continue;
      llvm::FastMathFlags flags = i.getFastMathFlags();
      flags.setAllowContract(false);
      i.copyFastMathFlags(flags);
    }
  }
}

Expected<std::string> to_ptx(std::string_view bitcode, bool contract) {
  llvm::LLVMContext context;
  auto parsed = llvm::parseBitcodeFile(llvm::MemoryBufferRef(llvm::StringRef(bitcode.data(), bitcode.size()), "bitcode"), context);
  if (!parsed) return Error{GW_ERROR_INVALID_VALUE, "not bitcode this LLVM can read: " + llvm::toString(parsed.takeError())};
  llvm::Module& m = **parsed;
  if (!llvm::StringRef(m.getTargetTriple()).starts_with("nvptx64")) {
    return Error{GW_ERROR_INVALID_VALUE, "bitcode for " + (m.getTargetTriple().empty() ? "no target" : m.getTargetTriple()) + ", not for nvptx64"};
  }
  if (llvm::verifyModule(m, nullptr)) return Error{GW_ERROR_INVALID_VALUE, "the bitcode does not verify"};
  if (!contract) forbid_contraction(m);

  std::string why;
  const llvm::Target* const target = find_target(m.getTargetTriple(), &why);
  if (!target) return Error{GW_ERROR_NOT_SUPPORTED, "this LLVM has no NVPTX back end: " + why};
  llvm::TargetOptions options;
  options.AllowFPOpFusion = llvm::FPOpFusion::Standard;
  const std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(m.getTargetTriple(), kCpu, kFeatures, options, std::nullopt));
  m.setDataLayout(machine->createDataLayout());
  llvm::SmallString<0> text;
  llvm::raw_svector_ostream os(text);
  llvm::legacy::PassManager passes;
  if (machine->addPassesToEmitFile(passes, os, nullptr, llvm::CodeGenFileType::AssemblyFile)) {
    return Error{GW_ERROR_NOT_SUPPORTED, "the NVPTX back end cannot write PTX"};
  }
  static std::mutex one_at_a_time;     // the handler is global
  const std::lock_guard lock(one_at_a_time);
  const llvm::ScopedFatalErrorHandler handler(throw_backend_error);
  try {
    passes.run(m);
  } catch (const BackendError& e) {
    return Error{GW_ERROR_NOT_SUPPORTED, std::string("the NVPTX back end refuses this bitcode: ") + e.what()};
  }
  return std::string(text);
}

}  // namespace

Expected<Lowered> lower_bitcode(std::string_view bitcode, std::string_view kernel, llvm::LLVMContext& ctx, const LowerOptions& opts) {
  const auto text = to_ptx(bitcode, opts.contract);
  if (!text) return text.error();
  const std::string_view view = *text;
  const auto source = Source::parse({&view, 1});
  if (!source) return source.error();
  return lower(**source, kernel, ctx, opts);
}

}  // namespace gw::ptx
