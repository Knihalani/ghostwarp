#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>

#include "ptx/frontend.h"
#include "support/gw_test.h"
#include "support/samples.h"

using namespace gw;

TEST(PtxContract, ParsesAndLowersSaxpy) {
  const std::string_view text[] = {gwt::kSaxpyPtx};
  auto src = ptx::Source::parse(text);
  GW_SKIP_IF_STUB(src.code());
  ASSERT_TRUE(src.ok()) << src.error().detail;
  ASSERT_EQ((*src)->kernels().size(), 1u);
  EXPECT_EQ((*src)->kernels()[0], "saxpy");
  llvm::LLVMContext ctx;
  auto low = ptx::lower(**src, "saxpy", ctx);
  ASSERT_TRUE(low.ok()) << low.error().detail;
  EXPECT_EQ(low->info.param_bytes, 28u);
  ASSERT_EQ(low->info.params.size(), 4u);
  EXPECT_EQ(low->info.params[1].offset, 8u);
  EXPECT_EQ(low->info.params[1].kind, ParamKind::Pointer);
  const llvm::Function* f = low->module->getFunction("saxpy");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(f->arg_size(), 2u);
  EXPECT_FALSE(llvm::verifyModule(*low->module, nullptr));
}
TEST(PtxContract, ReportsTheLineOfASyntaxError) {
  const std::string_view text[] = {".version 7.0\n.target sm_70\n.address_size 64\n.visible .entry k() {\n  add.u32 %r1 %r2;\n}\n"};
  auto src = ptx::Source::parse(text);
  GW_SKIP_IF_STUB(src.code());
  ASSERT_FALSE(src.ok());
  EXPECT_EQ(src.code(), GW_ERROR_INVALID_PTX);
  EXPECT_NE(src.error().detail.find("line 5"), std::string::npos) << src.error().detail;
}
