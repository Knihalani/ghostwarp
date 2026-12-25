// planner.h - the executor that plans. FROZEN CONTRACT. Module: planner.
#pragma once
#include <memory>
#include <string_view>
#include <vector>

#include "planner/pass.h"
#include "runtime/device.h"

namespace gw::planner {

// The executor installed by the API layer: builds graphs from the log, runs the enabled passes, schedules what remains (inline, or split into
// chunks of about 5 us with the tuner choosing variants), notes writes in the ledger, reports, retires. With GW_CHECK=n it re-runs a sample of
// replaced node sets through the plain path into shadow memory, compares, and aborts loudly on a difference outside the used contract.
std::unique_ptr<rt::Executor> make_executor();

// The passes in order, enabled ones first resolved against GW_PASSES. Index = bit in gwLaunchReport::passes.
struct PassInfo { const char* name; int order; bool enabled; };
std::vector<PassInfo> list_passes();
bool set_pass_enabled(std::string_view name, bool on);  // tests, only while the device is idle
// Add a pass at run time (tests, experiments). Before the first launch.
void add_pass(std::unique_ptr<Pass> p);

// The passes that ship with the engine, in src/planner/builtin_passes.cpp.
std::vector<std::unique_ptr<Pass>> builtin_passes();

// Run one launch as submitted, split over the slots: the plain path, used by actions as fallback and by GW_CHECK as reference. fp may be null.
//   1. Tuner::choose, then reserve worker memory for every variant in the choice.
//   2. Inline if the estimate is trusted and below parallel_threshold_ns(), else parallel with chunks of about 5 us.
//   3. Cut: if the variant's traits name a chunk box, cut the global id space into such boxes, rounded so that two calls do not write the same cache line of the
//      widest output, and call the Box entry; else ranges of blocks. Never above max_threads_per_call.
//   4. may_spin kernels: blocks in ascending order, chunks of one block, RegionOptions::ascending.
//   5. MXCSR from the plan. Count launches whose fp_flags show denormals; warn once per kernel at GW_LOG=1 with the measured slowdown and the hint to
//      GW_CONTRACT_FTZ, and set GW_REPORT_DENORMALS.
rt::Fault run_launch(const rt::LaunchOp& op, const analysis::ConcreteFootprint* fp, ExecEnv& env);

}  // namespace gw::planner
