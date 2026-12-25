#include "reform/reform.h"
#include "runtime/pool.h"
#include "support/backend_check.h"
#include "support/samples.h"

using namespace gw;

TEST(ReformContract, HandlesOrRefusesSaxpy) {
  auto be = reform::make_reform_backend();
  jit::CompileSpec spec;
  spec.backend = be->id();
  spec.isa = isa();
  auto c = gwt::compile(*be, gwt::kSaxpyIR, gwt::saxpy_info(), spec);
  GW_SKIP_IF_STUB(c.code());
  if (!c.ok()) { EXPECT_EQ(c.code(), GW_ERROR_NOT_SUPPORTED); EXPECT_FALSE(c.error().detail.empty()); return; }
  gwt::Saxpy s(5, 32);
  ASSERT_EQ(rt::reserve_worker_memory(0, c->frame_bytes(32, 5 * 32), 0), GW_OK);
  c->blocks(&s.launch, &rt::worker_ctx(0), 0, 5);
  s.expect_done();
}
