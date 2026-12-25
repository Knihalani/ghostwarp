#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <cmath>

#include "mathlib/mathlib.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"

using namespace gw;

TEST(MathlibContract, VectorExpMatchesScalarEvalOnEveryLane) {
  const mathlib::FunctionInfo* f = mathlib::lookup("__gw_expf");
  if (!f) GTEST_SKIP() << "not implemented yet: mathlib";
  EXPECT_EQ(f->name, "expf"); EXPECT_EQ(f, mathlib::lookup("__nv_expf"));
  auto ctx = std::make_unique<llvm::LLVMContext>();
  auto m = gwt::parse_ir("", *ctx);
  llvm::Function* v = mathlib::declare_vector(*m, "__gw_expf", 16);
  ASSERT_NE(v, nullptr);
  auto* ptr = llvm::PointerType::get(*ctx, 0);
  auto* vt = llvm::FixedVectorType::get(llvm::Type::getFloatTy(*ctx), 16);
  auto* w = llvm::Function::Create(llvm::FunctionType::get(llvm::Type::getVoidTy(*ctx), {ptr, ptr}, false), llvm::Function::ExternalLinkage, "w", *m);
  llvm::IRBuilder<> b(llvm::BasicBlock::Create(*ctx, "e", w));
  auto* mask = llvm::Constant::getAllOnesValue(llvm::FixedVectorType::get(b.getInt1Ty(), 16));
  b.CreateAlignedStore(b.CreateCall(v, {b.CreateAlignedLoad(vt, w->getArg(0), llvm::Align(4)), mask}), w->getArg(1), llvm::Align(4));
  b.CreateRetVoid();
  ASSERT_EQ(mathlib::link(*m, isa()), GW_OK) << error_detail();
  gwt::MiniJit jit;
  for (auto& s : mathlib::symbols()) jit.define(s.name, s.address);
  jit.add(std::move(m), std::move(ctx));
  auto fn = jit.fn<void (*)(const float*, float*)>("w");
  float x[16], y[16];
  for (int i = 0; i < 16; i++) x[i] = float(i) * 6.3f - 50.0f;
  fn(x, y);
  for (int i = 0; i < 16; i++) {
    float s; ASSERT_TRUE(mathlib::eval(*f, &x[i], &s));
    EXPECT_EQ(s, y[i]) << x[i];
    EXPECT_NEAR(s / std::exp(double(x[i])), 1.0, 4e-7);
  }
}
