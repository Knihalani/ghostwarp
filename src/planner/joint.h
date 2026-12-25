// joint.h - one kernel that does the work of several launches, thread by thread. Private to the planner.
//
// Legal if every thread of the later launches depends only on the same thread of the earlier ones, and all launches have the same grid and block. Data that
// would travel from one launch to the next through a dead array stays in a register: the array's slot is given a private cell instead of memory.
#pragma once
#include <span>
#include <string>
#include <vector>

#include "base/kernel_info.h"
#include "base/status.h"

namespace llvm { class Function; class Module; }
namespace gw::jit { class Kernel; }

namespace gw::planner {

struct JointSpec {
  // Accesses of a part through this slot go to a private cell: every thread touches exactly the `cell_bytes[cell]` bytes at one address through it, and
  // nobody outside the joint launch looks at that memory.
  struct PrivateSlot { uint32_t part, slot, cell; };

  std::vector<const KernelInfo*> infos;      // of the parts, in the order of the launches
  std::vector<uint32_t> cell_bytes;
  std::vector<PrivateSlot> private_slots;

  // The parameter block of the joint kernel is that of the parts one after the other, each at a multiple of 16.
  uint32_t param_offset(size_t part) const;
  uint32_t param_bytes() const { return param_offset(infos.size()); }
  std::string key() const;                   // identifies the transformation, given the parts
};

// Builds the body in `m` from the parts' functions, which are inlined, and fills in *info: name and parameters; the engine derives the rest. For
// Engine::derive_joint. GW_ERROR_NOT_SUPPORTED if a private slot is used for more than plain loads and stores of whole cells.
gwResult build_joint(llvm::Module& m, std::span<llvm::Function* const> parts, const JointSpec& spec, KernelInfo* info);

// The kernel, from the engine's cache if it exists already. Does not compile it.
Expected<jit::Kernel*> joint_kernel(std::span<jit::Kernel* const> parts, const JointSpec& spec);

}  // namespace gw::planner
