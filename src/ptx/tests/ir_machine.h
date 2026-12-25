// ir_machine.h - runs lowered kernels in tests: scalar machine code, one fiber per GPU thread, and plain C++ behind every gw.* function.
//
// The interpreter shares no code with lowering, and this machine shares none with the interpreter. What all three agree on is probably right.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "base/abi.h"
#include "ptx/frontend.h"

namespace gwt {

class IrMachine {
 public:
  using Symbols = std::map<std::string, void*>;  // storage of module variables

  // Takes over the module. optimise: run LLVM's -O2 pipeline first, as the engine does; that is where wrong attributes show.
  IrMachine(gw::ptx::Lowered kernel, std::unique_ptr<llvm::LLVMContext> context, const Symbols& symbols, bool optimise = true);
  ~IrMachine();

  // Runs all blocks. Sets MXCSR as KernelInfo::ftz demands. Returns "" or what stopped the launch. Threads that wait for each other in loops hang.
  std::string run(const gw::GwLaunch& launch);

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

// Runs what happens in its lifetime under another MXCSR.
class FloatMode {
 public:
  explicit FloatMode(uint32_t mxcsr);
  ~FloatMode();
  FloatMode(const FloatMode&) = delete;
  FloatMode& operator=(const FloatMode&) = delete;

 private:
  uint32_t saved_;
};

}  // namespace gwt
