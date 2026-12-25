#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "lift/lift.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/samples.h"

using namespace gw;

TEST(LiftContract, RefusesWhatItDoesNotKnowWithAReason) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(gwt::kSaxpyIR, ctx);
  gwt::Saxpy s(4, 32);
  auto p = lift::lift(*m->getFunction("saxpy"), gwt::saxpy_info(), s.launch, {}, GW_CONTRACT_EXACT);
  GW_SKIP_IF_STUB(p.code());
  if (p.ok()) {  // a recogniser for axpy is allowed, but it must be exact
    EXPECT_EQ(p->used_contract, 0u);
    uint64_t slots[4];
    load_slots(gwt::saxpy_info(), s.launch.params, {}, slots);
    ASSERT_TRUE(lift::bindable(*p, slots));
    EXPECT_EQ(p->run(slots), rt::kNoFault);
    s.expect_done();
  } else {
    EXPECT_EQ(p.code(), GW_ERROR_NOT_SUPPORTED);
    EXPECT_FALSE(p.error().detail.empty());
  }
}
