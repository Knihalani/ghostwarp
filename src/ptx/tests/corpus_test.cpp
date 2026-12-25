// Real compiler output: every file parses and every kernel lowers to verified IR that keeps to the contract.
#include <gtest/gtest.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "base/kernel_ir.h"
#include "ptx/frontend.h"

namespace {

using namespace gw;

std::vector<std::filesystem::path> files() {
  std::vector<std::filesystem::path> r;
  for (const auto& f : std::filesystem::recursive_directory_iterator(GW_PTX_CORPUS)) if (f.path().extension() == ".ptx") r.push_back(f.path());
  std::sort(r.begin(), r.end());
  return r;
}

// Every gw.* function a kernel calls must be one that the contract knows, with the right attributes, or no back end will accept it.
void check_callees(const llvm::Module& m, const std::string& where) {
  for (const llvm::Function& f : m) {
    if (!f.isDeclaration() || f.isIntrinsic()) continue;
    const std::string name = f.getName().str();
    if (name.starts_with("gw_rt_") || name.starts_with("__gw_") || name.starts_with("__nv_")) continue;
    const ir::IntrInfo info = ir::parse(name);
    EXPECT_TRUE(bool(info)) << where << ": " << name << " is not in the contract";
    EXPECT_EQ(info.convergent, f.isConvergent()) << where << ": " << name;
  }
}

TEST(Corpus, EveryKernelLowers) {
  const auto all = files();
  ASSERT_GT(all.size(), 100u) << GW_PTX_CORPUS;
  size_t kernels = 0;
  for (const auto& path : all) {
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    const std::string contents = text.str();
    const std::string_view view = contents;
    const auto source = ptx::Source::parse({&view, 1});
    ASSERT_TRUE(source.ok()) << path << ": " << source.error().detail;
    std::string name;
    EXPECT_FALSE((*source)->has_unresolved_externs(&name)) << path << ": " << name;
    EXPECT_FALSE((*source)->kernels().empty()) << path;
    for (const std::string& kernel : (*source)->kernels()) {
      llvm::LLVMContext context;
      const auto low = ptx::lower(**source, kernel, context);
      ASSERT_TRUE(low.ok()) << path << ", " << kernel << ": " << low.error().detail;
      std::string why;
      llvm::raw_string_ostream os(why);
      ASSERT_FALSE(llvm::verifyModule(*low->module, &os)) << path << ", " << kernel << ": " << why;
      check_callees(*low->module, path.filename().string() + ", " + kernel);
      const auto described = ptx::describe(**source, kernel);
      ASSERT_TRUE(described.ok());
      EXPECT_EQ(described->param_bytes, low->info.param_bytes);
      EXPECT_EQ(described->static_shared, low->info.static_shared);
      kernels++;
    }
  }
  std::printf("%zu files, %zu kernels\n", all.size(), kernels);
}

}  // namespace
