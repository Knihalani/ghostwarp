// lower(), describe(): one kernel with everything it reaches, as a module of its own.
#include "ptx/lower.h"

#include <llvm/Analysis/TargetLibraryInfo.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#include <llvm/Transforms/Scalar/SROA.h>
#include <llvm/Transforms/Utils/Local.h>

#include "base/kernel_ir.h"
#include "ptx/addresses.h"
#include "ptx/flush.h"
#include "ptx/spin.h"

namespace gw::ptx {
namespace {

// The x86-64 System V layout, as clang writes it.
constexpr const char* kDataLayout = "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128";
constexpr const char* kTriple = "x86_64-unknown-linux-gnu";

// SROA with everything it needs. Setting up the analysis managers costs more than running the pass on a small function.
class RegistersToValues {
 public:
  RegistersToValues() : library_(llvm::Triple(kTriple)) {
    library_.disableAllFunctions();  // no function is a library function here, whatever its name
    functions_.registerPass([this] { return llvm::TargetLibraryAnalysis(library_); });
    llvm::PassBuilder builder;
    builder.registerModuleAnalyses(modules_);
    builder.registerCGSCCAnalyses(sccs_);
    builder.registerFunctionAnalyses(functions_);
    builder.registerLoopAnalyses(loops_);
    builder.crossRegisterProxies(loops_, functions_, sccs_, modules_);
  }
  void run(llvm::Function& f) {
    llvm::SROAPass(llvm::SROAOptions::PreserveCFG).run(f, functions_);
    functions_.clear(f, f.getName());
  }

 private:
  llvm::TargetLibraryInfoImpl library_;
  llvm::LoopAnalysisManager loops_;
  llvm::FunctionAnalysisManager functions_;
  llvm::CGSCCAnalysisManager sccs_;
  llvm::ModuleAnalysisManager modules_;
};

// Arrays that did not turn into values. Of functions that call each other, all count, although not all may be active at once.
uint32_t private_bytes(const llvm::Module& m) {
  uint64_t bytes = 0;
  for (const llvm::Function& f : m) {
    for (const llvm::Instruction& i : llvm::instructions(f)) {
      const auto* const a = llvm::dyn_cast<llvm::AllocaInst>(&i);
      if (a && a->isStaticAlloca()) bytes += m.getDataLayout().getTypeAllocSize(a->getAllocatedType());
    }
  }
  return uint32_t(bytes);
}

}  // namespace

ModuleLowering::ModuleLowering(const KernelView& v, llvm::LLVMContext& c, const LowerOptions& o)
    : view(v), context(c), options(o), module(std::make_unique<llvm::Module>(v.kernel->name, c)), info(basic_info(v)) {
  module->setDataLayout(kDataLayout);
  module->setTargetTriple(kTriple);
  info.contracted = o.contract;
}

Lowered ModuleLowering::run() {
  info.ftz = choose_ftz_mode(view);
  RegistersToValues registers;
  for (const Function* source : view.functions) {
    llvm::Function& f = *function(*source);
    FunctionLowering(*this, *source, &f).run();
    llvm::removeUnreachableBlocks(f);
    registers.run(f);
    remove_undefined_operands(f);
    resolve_flushes(f, info.ftz);
    rebuild_addresses(f);
    mark_parameter_loads(f);
  }
  std::string why;
  llvm::raw_string_ostream os(why);
  if (llvm::verifyModule(*module, &os)) {
    throw KernelError(GW_ERROR_UNKNOWN, view.kernel->name + ": lowering made invalid IR, please report this: " + why.substr(0, 400));
  }
  info.may_spin = may_spin(*module);
  info.local_bytes = private_bytes(*module);
  return {std::move(module), std::move(info)};
}

llvm::Type* ModuleLowering::type(Type t) {
  switch (t) {
    case Type::Pred: return llvm::Type::getInt1Ty(context);
    case Type::F16: return llvm::Type::getHalfTy(context);
    case Type::F32: return llvm::Type::getFloatTy(context);
    case Type::F64: return llvm::Type::getDoubleTy(context);
    default: return llvm::Type::getIntNTy(context, bits(t));  // also bf16 and packed types: handled by their bits
  }
}

llvm::SyncScope::ID ModuleLowering::scope(bool block) {
  return context.getOrInsertSyncScopeID(block ? ir::kScopeBlock : ir::kScopeDevice);
}

llvm::Function* ModuleLowering::function(const Function& f) {
  llvm::Function*& known = functions_[&f];
  if (known) return known;
  llvm::Type* const pointer = llvm::PointerType::getUnqual(context);
  const size_t n = f.is_entry ? 2 : 1 + f.rets.size() + f.params.size();
  auto* const type = llvm::FunctionType::get(llvm::Type::getVoidTy(context), std::vector<llvm::Type*>(n, pointer), false);
  // The prefix keeps a device function called memcpy or sinf from being taken for the one of the C library.
  known = f.is_entry ? llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, f.name, *module)
                     : llvm::Function::Create(type, llvm::GlobalValue::InternalLinkage, "device." + f.name, *module);
  known->setDoesNotThrow();
  if (f.is_entry) {
    known->getArg(0)->setName("params");
    known->getArg(0)->addAttr(llvm::Attribute::NoAlias);
    known->getArg(0)->addAttr(llvm::Attribute::ReadOnly);
    known->getArg(1)->setName("shared");
    known->getArg(1)->addAttr(llvm::Attribute::NoAlias);
  } else {
    known->getArg(0)->setName("shared");
  }
  return known;
}

llvm::Value* ModuleLowering::variable(const Variable& v) {
  if (llvm::GlobalVariable* g = module->getNamedGlobal(v.name)) return g;
  auto* const type = llvm::ArrayType::get(llvm::Type::getInt8Ty(context), v.size);
  auto* const g = new llvm::GlobalVariable(*module, type, false, llvm::GlobalValue::ExternalLinkage, nullptr, v.name);
  g->setAlignment(llvm::Align(v.align));
  return g;
}

llvm::Function* ModuleLowering::callee(const std::string& name, llvm::Type* result, llvm::ArrayRef<llvm::Type*> args, Effect effect) {
  if (llvm::Function* f = module->getFunction(name)) return f;
  auto* const f = llvm::Function::Create(llvm::FunctionType::get(result, args, false), llvm::GlobalValue::ExternalLinkage, name, *module);
  f->setDoesNotThrow();
  if (effect == Effect::Pure || effect == Effect::Cross) {
    f->setDoesNotAccessMemory();
    f->setWillReturn();
  }
  if (effect == Effect::Cross || effect == Effect::Barrier) f->setConvergent();
  return f;
}

namespace {

template <class F> auto at_boundary(F&& f) -> Expected<decltype(f())> {
  try {
    return f();
  } catch (const KernelError& e) {
    return Error{e.code, e.what()};
  }
}

}  // namespace

Expected<Lowered> lower(const Source& src, std::string_view kernel, llvm::LLVMContext& ctx, const LowerOptions& opts) {
  return at_boundary([&] {
    const KernelView view = view_kernel(src.ast(), kernel);
    return ModuleLowering(view, ctx, opts).run();
  });
}

Expected<KernelInfo> describe(const Source& src, std::string_view kernel) {
  return at_boundary([&] { return basic_info(view_kernel(src.ast(), kernel)); });
}

}  // namespace gw::ptx
