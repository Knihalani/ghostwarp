// Stub.
#include "planner/planner.h"

namespace gw::planner {
rt::Fault run_launch(const rt::LaunchOp&, const analysis::ConcreteFootprint*, ExecEnv&) { return rt::fault_trap(GW_ERROR_NOT_IMPLEMENTED); }
}  // namespace gw::planner
