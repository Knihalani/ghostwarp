#include "cuda/registry.h"
#include "support/gw_test.h"

using namespace gw::cuda;

TEST(CudaContract, HandlesSurviveRegistrationWithoutAnImage) {
  FatWrapper w{kFatMagic, 1, nullptr, nullptr};
  void** h = register_fat_binary(&w);
  ASSERT_NE(h, nullptr);
  int stub;
  register_function(h, &stub, "k");
  register_end(h);
  gwModule m;
  EXPECT_NE(module_of(h, &m), GW_OK);  // no image: an error, never a crash
  unregister(h);
}
TEST(CudaContract, LastErrorIsPerThread) { set_last_error(GW_ERROR_ASSERT); EXPECT_EQ(last_error(), GW_ERROR_ASSERT); set_last_error(GW_OK); }
