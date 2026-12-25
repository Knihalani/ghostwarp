#include "interp/interp.h"
#include "support/gw_test.h"
#include "support/samples.h"

using namespace gw;

TEST(InterpContract, RunsSaxpy) {
  const std::string_view text[] = {gwt::kSaxpyPtx};
  auto src = ptx::Source::parse(text);
  GW_SKIP_IF_STUB(src.code());
  gwt::Saxpy s(3, 32);
  WorkerCtx ctx;
  auto r = interp::run_blocks(**src, "saxpy", {}, s.launch, ctx, 0, s.launch.nblocks);
  GW_SKIP_IF_STUB(r.code());
  ASSERT_TRUE(r.ok()) << r.error().detail;
  s.expect_done();
}
