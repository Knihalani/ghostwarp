#include <gtest/gtest.h>
#include <llvm/AsmParser/Parser.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/raw_ostream.h>

#include "ptx/frontend.h"

namespace {

using namespace gw;

std::string bitcode(const std::string& ir) {
  llvm::LLVMContext context;
  llvm::SMDiagnostic diagnostic;
  const auto m = llvm::parseAssemblyString(ir, diagnostic, context);
  if (!m) { ADD_FAILURE() << diagnostic.getMessage().str(); return ""; }
  std::string bytes;
  llvm::raw_string_ostream os(bytes);
  llvm::WriteBitcodeToFile(*m, os);
  return os.str();
}

const char* const kKernel = R"(
target datalayout = "e-i64:64-i128:128-v16:16-v32:32-n16:32:64"
target triple = "nvptx64-nvidia-cuda"
declare i32 @llvm.nvvm.read.ptx.sreg.tid.x()
declare void @llvm.nvvm.barrier0()
@box = internal addrspace(3) global [32 x float] undef, align 4
define void @work(ptr nocapture %out, float %a, i32 %n) {
  %t = call i32 @llvm.nvvm.read.ptx.sreg.tid.x()
  %i = zext i32 %t to i64
  %p = getelementptr float, ptr %out, i64 %i
  %x = load float, ptr %p, align 4
  %m = fmul contract float %x, %a
  %s = fadd contract float %m, 1.0
  %q = getelementptr [32 x float], ptr addrspace(3) @box, i64 0, i64 %i
  store float %s, ptr addrspace(3) %q, align 4
  call void @llvm.nvvm.barrier0()
  %r = load float, ptr addrspace(3) %q, align 4
  store float %r, ptr %p, align 4
  ret void
}
!nvvm.annotations = !{!0}
!0 = !{ptr @work, !"kernel", i32 1}
)";

TEST(Bitcode, TakesTheSameWayAsPtx) {
  const std::string bytes = bitcode(kKernel);
  for (const bool contract : {false, true}) {
    llvm::LLVMContext context;
    ptx::LowerOptions options;
    options.contract = contract;
    const auto low = ptx::lower_bitcode(bytes, "work", context, options);
    ASSERT_TRUE(low.ok()) << low.error().detail;
    EXPECT_EQ(low->info.params.size(), 3u);
    EXPECT_EQ(low->info.param_bytes, 16u);
    EXPECT_EQ(low->info.static_shared, 128u);
    EXPECT_TRUE(low->info.uses_barrier);
    EXPECT_NE(low->module->getFunction("gw.tid.x"), nullptr);
    const llvm::Function* const f = low->module->getFunction("work");
    ASSERT_NE(f, nullptr);
    EXPECT_EQ(f->arg_size(), 2u);
    int products = 0;                // fused only if the caller allows it
    for (const llvm::Instruction& i : llvm::instructions(*f)) products += i.getOpcode() == llvm::Instruction::FMul;
    EXPECT_EQ(products, contract ? 0 : 1);
  }
}

TEST(Bitcode, RefusesWhatItCannotRead) {
  llvm::LLVMContext context;
  EXPECT_EQ(ptx::lower_bitcode("this is not bitcode", "k", context).code(), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(ptx::lower_bitcode(bitcode("target triple = \"x86_64-linux-gnu\"\ndefine void @k() { ret void }\n"), "k", context).code(), GW_ERROR_INVALID_VALUE);
  EXPECT_EQ(ptx::lower_bitcode(bitcode(kKernel), "other", context).code(), GW_ERROR_NOT_FOUND);
}

}  // namespace
