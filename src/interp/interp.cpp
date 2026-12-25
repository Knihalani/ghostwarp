// Stub. Prototype: scratchpad ptx-cuda/frontend/interp.{h,cpp}.
#include "interp/interp.h"

namespace gw::interp {
Expected<uint64_t> run_blocks(const ptx::Source&, std::string_view, const Resolve&, const GwLaunch&, WorkerCtx&, uint64_t, uint64_t) { return not_implemented("interp::run_blocks"); }
}  // namespace gw::interp
