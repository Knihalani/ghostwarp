// The executor that runs operations one after the other, exactly as submitted. run_now works, on one slot; draining the log is a stub.
#include "runtime/device.h"
#include "runtime/ledger.h"

namespace gw::rt {
namespace {

class InOrder final : public Executor {
 public:
  void drain(OpLog& log, uint64_t until, uint32_t) override { log.retire_to(until, fault_trap(GW_ERROR_NOT_IMPLEMENTED)); }

  Fault run_now(const LaunchOp& op, uint32_t, uint32_t slot) override {
    const jit::Variant* v = op.plan->cls->best.load(std::memory_order_acquire);
    if (!v) return fault_trap(GW_ERROR_NOT_SUPPORTED);
    const size_t frame = v->traits.frame_bytes(op.launch.threads_per_block, op.launch.nblocks * op.launch.threads_per_block);
    if (reserve_worker_memory(op.launch.shared_bytes, frame, 0) != GW_OK) return fault_trap(GW_ERROR_OUT_OF_MEMORY);
    if (Ledger& l = Ledger::get(); l.idle()) l.note_unknown();
    struct Run { const LaunchOp* op; const jit::Variant* v; uint32_t slot; } run{&op, v, slot};
    RegionOptions opt;
    opt.mxcsr = op.plan->mxcsr;
    return run_inline(1, [](void* c, uint32_t, uint32_t, uint32_t) {
      const Run& r = *static_cast<Run*>(c);
      r.v->blocks(&r.op->launch, &worker_ctx(r.slot), 0, r.op->launch.nblocks);
    }, &run, opt);
  }

  Admission admit(const LaunchOp&) override { return {}; }
};

}  // namespace
std::unique_ptr<Executor> make_inorder_executor() { return std::make_unique<InOrder>(); }
}  // namespace gw::rt
