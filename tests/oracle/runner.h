// runner.h - runs a launch specification on the reference machine.
#pragma once
#include "machine.h"
#include "spec.h"

namespace gwref {

struct RunResult {
  std::vector<uint8_t> dump;
  std::string printed;
  Statistics stats;
};

// Throws Fault, Error or gwspec::SpecError.
RunResult run_spec(Module& module, const gwspec::Spec& spec, const Options& options);

}  // namespace gwref
