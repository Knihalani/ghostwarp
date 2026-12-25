// kernel_view.h - what one kernel of a program consists of. Private to src/ptx and src/interp.
//
// Lowering, describe() and the interpreter all need the same answers: which functions the kernel reaches, where its shared
// variables live, how its parameters are packed. They are computed here, once, so that they cannot disagree.
#pragma once
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/kernel_info.h"
#include "ptx/ast.h"

namespace gw::ptx {

// A kernel cannot be lowered or run. Thrown inside the module, turned into gw::Error at its boundary.
struct KernelError : std::runtime_error {
  KernelError(gwResult code_, const std::string& what) : std::runtime_error(what), code(code_) {}
  gwResult code;
};
[[noreturn]] void fail_unsupported(const Inst& inst, const std::string& why = "");  // names the instruction and its line
[[noreturn]] void fail_invalid(const Inst& inst, const std::string& why);

struct KernelView {
  const Ast* ast = nullptr;
  const Function* kernel = nullptr;
  std::vector<const Function*> functions;  // with bodies, in the order they are first reached; functions[0] == kernel
  bool is_recursive = false;
  std::unordered_map<const Variable*, uint32_t> shared_offsets;  // statically sized .shared variables
  uint32_t static_shared = 0;
  std::vector<ParamInfo> params;     // kinds filled in by a scan of how the values are used
  uint32_t param_bytes = 0;

  // The functions an indirect call can reach: every function of the program whose address is taken and whose parameters fit.
  std::vector<const Function*> targets(const Prototype& p) const;
};

// Throws KernelError: GW_ERROR_NOT_FOUND if there is no such kernel.
KernelView view_kernel(const Ast& ast, std::string_view kernel);

// Does the kernel compute with numbers of this type (or pairs of them), beyond loading, storing and choosing between them?
bool computes_with(const KernelView& view, Type type);

// The parts of KernelInfo that follow from the PTX without lowering.
KernelInfo basic_info(const KernelView& view);

}  // namespace gw::ptx
