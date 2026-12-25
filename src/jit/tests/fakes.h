// fakes.h - programs from LLVM IR and back ends that are simple, or broken on purpose, so that the engine is tested without its neighbours.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "jit/engine/impl.h"

namespace gwt {

// Runs the kernel for one thread after the other. Handles the position functions, no barriers, no shared memory. Honours SlotEquals, spec.grid and NoAlias (which it
// only records). Its proposals and failures are set by the test.
class LoopBackend final : public gw::jit::Backend {
 public:
  explicit LoopBackend(gw::jit::BackendId id) : id_(id) {}
  gw::jit::BackendId id() const override { return id_; }
  std::vector<gw::jit::Proposal> propose(const gw::KernelInfo&, const gw::analysis::KernelSummary&, const gw::GwLaunch&, std::span<const gw::Range>, uint32_t entries,
                                         uint32_t contract) const override;
  gw::Expected<gw::jit::Emitted> emit(gw::jit::BackendInput in, const gw::jit::CompileSpec& spec) const override;

  std::vector<gw::jit::Proposal> proposals = {{}};
  // Called at the start of emit(), to fail in some way.
  std::function<gw::Expected<bool>(gw::jit::BackendInput&, const gw::jit::CompileSpec&)> before;
  bool use_guards = true;

 private:
  gw::jit::BackendId id_;
};

// A program whose kernels are IR texts in the form after lowering.
struct IrProgram {
  IrProgram& kernel(std::string_view ir, gw::KernelInfo info);
  IrProgram& variable(gw::ptx::GlobalVar v);
  std::shared_ptr<gw::jit::Program> load(const gw::jit::ProgramOptions& options = {}) const;

  std::map<std::string, std::pair<std::string, gw::KernelInfo>> kernels;
  std::vector<gw::ptx::GlobalVar> variables;
};

}  // namespace gwt
