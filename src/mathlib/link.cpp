// link.cpp - declaring and defining the vector versions in a module of generated code.
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Module.h>

#include <optional>
#include <string>
#include <vector>

#include "mathlib/mathlib.h"
#include "mathlib/signature.h"
#include "mathlib/widen.h"

namespace gw::mathlib {
namespace {

using namespace llvm;

// A vector version is called "gwm.v<lanes>.<name>", or "gwm.v<lanes>.approx.<name>".
struct Version { const FunctionInfo* info; uint32_t lanes; bool approx; };

std::string version_name(const Version& v) { return ("gwm.v" + Twine(v.lanes) + (v.approx ? ".approx." : ".") + Twine(StringRef(v.info->name))).str(); }

std::optional<Version> parse_version(StringRef name) {
  Version v{nullptr, 0, false};
  if (!name.consume_front("gwm.v") || name.consumeInteger(10, v.lanes) || !name.consume_front(".")) return std::nullopt;
  v.approx = name.consume_front("approx.");
  for (const FunctionInfo& f : functions()) if (StringRef(f.name) == name) v.info = &f;
  return v.info ? std::optional(v) : std::nullopt;
}

Type* scalar_type(LLVMContext& ctx, Kind k, Ty real) {
  if (k == Kind::I32) return Type::getInt32Ty(ctx);
  if (k == Kind::I64) return Type::getInt64Ty(ctx);
  return real == Ty::F64 ? Type::getDoubleTy(ctx) : Type::getFloatTy(ctx);
}

// lanes == 0: the scalar function without a mask.
FunctionType* function_type(LLVMContext& ctx, const FunctionInfo& f, uint32_t lanes) {
  const Signature s = signature(f);
  auto type = [&](Type* t) -> Type* { return lanes ? FixedVectorType::get(t, lanes) : t; };
  SmallVector<Type*, 5> params;
  for (int i = 0; i < s.args; i++) params.push_back(type(scalar_type(ctx, s.arg[i], f.ty)));
  if (lanes) params.push_back(type(Type::getInt1Ty(ctx)));
  Type* one = type(scalar_type(ctx, s.result, f.ty));
  Type* result = s.results == 1 ? one : StructType::get(ctx, SmallVector<Type*, 2>(s.results, one));
  return FunctionType::get(result, params, false);
}

void set_pure(Function& f) {
  f.setDoesNotThrow();
  f.setWillReturn();
  f.setDoesNotAccessMemory();
}

// Code generation attributes for the definition: those of a caller, so that it can be inlined there and uses the same registers.
AttrBuilder caller_attributes(Function& f, Isa isa) {
  AttrBuilder b(f.getContext());
  for (User* u : f.users()) {
    auto* call = dyn_cast<CallBase>(u);
    if (!call || !call->getFunction()) continue;
    for (StringRef key : {"target-cpu", "target-features", "tune-cpu", "prefer-vector-width", "min-legal-vector-width"})
      if (Attribute a = call->getFunction()->getFnAttribute(key); a.isValid()) b.addAttribute(a);
    break;
  }
  if (isa >= Isa::Avx512Base) {  // without these LLVM splits 512-bit vectors
    if (!b.contains("prefer-vector-width")) b.addAttribute("prefer-vector-width", "512");
    if (!b.contains("min-legal-vector-width")) b.addAttribute("min-legal-vector-width", "512");
  }
  return b;
}

gwResult define(Module& m, Library& library, Isa isa, Function& f, const Version& v) {
  LLVMContext& ctx = m.getContext();
  if (f.getFunctionType() != function_type(ctx, *v.info, v.lanes))
    return set_error({GW_ERROR_INVALID_VALUE, "math function " + f.getName().str() + " is declared with the wrong type"});
  const bool approx = v.approx && isa >= Isa::Avx512Base;
  Function* source = library.find(((approx ? "gwm_approx_" : "gwm_") + Twine(StringRef(v.info->name))).str());
  if (!source) return set_error({GW_ERROR_UNKNOWN, library.error().empty() ? "math library has no " + std::string(v.info->name) : library.error()});

  const AttrBuilder attributes = caller_attributes(f, isa);
  f.setLinkage(GlobalValue::InternalLinkage);
  f.addFnAttrs(attributes);
  f.addFnAttr(Attribute::AlwaysInline);
  set_pure(f);

  const uint32_t lanes = std::max(v.lanes, 1u);
  const bool wide = isa >= Isa::Avx512Base && lanes * size_of(v.info->ty) >= 64;
  Widener widener(m, library, isa, {lanes, lanes == 1, wide ? 512u : 256u}, attributes);

  IRBuilder<> b(BasicBlock::Create(ctx, "", &f));
  SmallVector<Value*, 5> args;
  for (Argument& a : f.args()) args.push_back(v.lanes == 1 ? b.CreateExtractElement(&a, uint64_t(0)) : &a);
  Value* active = v.lanes ? args.pop_back_val() : nullptr;
  if (active) {
    // A subnormal number in a dead lane would cost a microcode assist in every operation it meets.
    for (Value*& a : args) {
      Type* t = a->getType();
      a = b.CreateSelect(active, a, t->isFPOrFPVectorTy() ? ConstantFP::get(t, 1.0) : ConstantInt::get(t, 1));
    }
  }
  SmallVector<Value*, 2> results;
  if (!widener.emit(b, *source, args, active, &results)) return set_error({GW_ERROR_UNKNOWN, "math function " + std::string(v.info->name) + ": " + widener.error()});

  Type* one = f.getReturnType()->isStructTy() ? f.getReturnType()->getStructElementType(0) : f.getReturnType();
  auto finished = [&](Value* r) { return v.lanes == 1 ? b.CreateInsertElement(PoisonValue::get(one), r, uint64_t(0)) : r; };
  if (results.size() == 1) {
    b.CreateRet(finished(results[0]));
  } else {
    Value* all = PoisonValue::get(f.getReturnType());
    for (unsigned i = 0; i < results.size(); i++) all = b.CreateInsertValue(all, finished(results[i]), i);
    b.CreateRet(all);
  }
  return GW_OK;
}

}  // namespace

llvm::Function* declare_vector(llvm::Module& m, std::string_view callee, uint32_t lanes, bool approx) {
  const FunctionInfo* info = lookup(callee);
  if (!info || !std::has_single_bit(lanes) || lanes * size_of(info->ty) > 64) return nullptr;
  const Version v{info, lanes, approx && lanes > 1 && has_approx_version(*info)};
  const std::string name = version_name(v);
  if (Function* f = m.getFunction(name)) return f;
  auto* f = Function::Create(function_type(m.getContext(), *info, lanes), GlobalValue::ExternalLinkage, name, m);
  set_pure(*f);
  return f;
}

gwResult link(llvm::Module& m, Isa isa) {
  std::vector<std::pair<Function*, Version>> todo;
  for (Function& f : m) {
    if (!f.isDeclaration()) continue;
    if (auto v = parse_version(f.getName())) todo.emplace_back(&f, *v);
    else if (const FunctionInfo* info = lookup(std::string_view(f.getName().data(), f.getName().size()))) todo.emplace_back(&f, Version{info, 0, false});
  }
  if (todo.empty()) return GW_OK;
  Library library(m.getContext());
  for (auto& [f, v] : todo)
    if (gwResult r = define(m, library, isa, *f, v); r != GW_OK) return r;
  return GW_OK;
}

}  // namespace gw::mathlib
