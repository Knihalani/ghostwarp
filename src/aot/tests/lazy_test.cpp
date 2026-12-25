// This program contains the whole compiler but is not linked with LLVM: see lazy/gen_lazy.py. All other tests of the module run in it as well.
#include "aot/lazy/lazy.h"

#include <fstream>

#include "aot/compile.h"
#include "support/gw_test.h"
#include "support/samples.h"

using namespace gw::aot;

namespace {
bool llvm_is_mapped() {
  std::ifstream maps("/proc/self/maps");
  for (std::string line; std::getline(maps, line);) if (line.find("libLLVM") != line.npos || line.find("gwllvm") != line.npos) return true;
  return false;
}
struct Load : testing::Environment {
  void SetUp() override {
    EXPECT_FALSE(llvm_is_mapped());  // static constructors have run by now: none of them needs LLVM
    EXPECT_FALSE(library_loaded());
    std::string why;
    ASSERT_TRUE(require_library(&why)) << why;
    EXPECT_TRUE(llvm_is_mapped());
  }
};
[[maybe_unused]] const auto* environment = testing::AddGlobalTestEnvironment(new Load);
}  // namespace

TEST(Lazy, CompilesOnceLoaded) {
  EXPECT_TRUE(library_loaded());
  auto k = canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info());
  ASSERT_TRUE(k.ok()) << k.error().detail;
  EXPECT_FALSE(canonical_from_ir("this is not IR", gwt::saxpy_info()).ok());
}
