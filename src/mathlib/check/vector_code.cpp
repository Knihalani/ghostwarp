#include "mathlib/check/vector_code.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include "mathlib/signature.h"

namespace gw::mathlib::check {

using namespace llvm;

std::string Variant::wrapper_name() const { return "test." + std::string(info->name) + ".v" + std::to_string(lanes) + (approx ? ".approx" : ""); }

namespace {

Type* llvm_type(LLVMContext& ctx, Ty t) {
  switch (t) {
    case Ty::F32: return Type::getFloatTy(ctx);
    case Ty::F64: return Type::getDoubleTy(ctx);
    case Ty::I64: return Type::getInt64Ty(ctx);
    default: return Type::getInt32Ty(ctx);
  }
}

// void wrapper(ptr args, ptr results, i64 mask)
void add_wrapper(Module& m, const Variant& v, Isa isa) {
  LLVMContext& ctx = m.getContext();
  const Signature s = signature(*v.info);
  auto* ptr = PointerType::get(ctx, 0);
  auto* type = FunctionType::get(Type::getVoidTy(ctx), {ptr, ptr, Type::getInt64Ty(ctx)}, false);
  auto* w = Function::Create(type, Function::ExternalLinkage, v.wrapper_name(), m);
  w->addFnAttr("target-cpu", isa >= Isa::Avx512Base ? "x86-64-v4" : "x86-64-v3");
  IRBuilder<> b(BasicBlock::Create(ctx, "", w));

  auto wide = [&](Kind k) -> Type* {
    Type* t = llvm_type(ctx, type_of(k, v.info->ty));
    return v.lanes ? FixedVectorType::get(t, v.lanes) : t;
  };
  SmallVector<Value*, 5> args;
  for (int k = 0; k < s.args; k++) args.push_back(b.CreateAlignedLoad(wide(s.arg[k]), b.CreateConstGEP1_64(b.getInt8Ty(), w->getArg(0), k * kStride), Align(4)));

  Value* r;
  if (v.lanes) {
    args.push_back(b.CreateBitCast(b.CreateTrunc(w->getArg(2), b.getIntNTy(v.lanes)), FixedVectorType::get(b.getInt1Ty(), v.lanes)));
    r = b.CreateCall(declare_vector(m, "__gw_" + std::string(v.info->name), v.lanes, v.approx), args);
  } else {
    SmallVector<Type*, 4> params;
    for (Value* a : args) params.push_back(a->getType());
    Type* result = wide(s.result);
    if (s.results == 2) result = StructType::get(ctx, {result, result});
    r = b.CreateCall(m.getOrInsertFunction("__gw_" + std::string(v.info->name), FunctionType::get(result, params, false)), args);
  }
  for (int k = 0; k < s.results; k++) {
    Value* one = s.results == 1 ? r : b.CreateExtractValue(r, k);
    b.CreateAlignedStore(one, b.CreateConstGEP1_64(b.getInt8Ty(), w->getArg(1), k * kStride), Align(4));
  }
  b.CreateRetVoid();
}

}  // namespace

VectorCode::VectorCode(std::vector<Variant> variants, Isa isa) {
  auto ctx = std::make_unique<LLVMContext>();
  auto m = gwt::parse_ir("", *ctx);
  for (const Variant& v : variants) add_wrapper(*m, v, isa);
  if (link(*m, isa) != GW_OK) {
    error_ = error_detail();
    return;
  }
  raw_string_ostream out(error_);
  if (verifyModule(*m, &out)) return;
  for (const Symbol& s : symbols()) jit_.define(s.name, s.address);
  jit_.add(std::move(m), std::move(ctx));
}

VectorCall VectorCode::get(const Variant& v) { return jit_.fn<VectorCall>(v.wrapper_name().c_str()); }

}  // namespace gw::mathlib::check
