// kernel_info.h - facts about one kernel entry. FROZEN CONTRACT. Plain data, no LLVM.
// Produced in two steps: ptx::lower() fills what it can see in the PTX (name, params, sizes, contracted, ftz); jit canonicalisation then recomputes the
// flags after all calls are inlined (a barrier inside a called function counts) and builds `globals` and `slots`. Consumers only ever see the second
// version, through jit::Kernel or BackendInput.
#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "base/types.h"

namespace gw {

enum class ParamKind : uint8_t { Int, UInt, Float, Pointer, Bytes };  // same values as GW_PARAM_*

struct ParamInfo {
  uint32_t offset = 0, size = 0, align = 1;
  ParamKind kind = ParamKind::UInt;  // Pointer: some address in the kernel is rooted at a load of this parameter. Bytes: a struct or array
};

// A scalar that is constant during a launch and that the kernel loads from a fixed place: one entry per distinct (source, offset, size). Parameters passed
// one by one, fields of structs and lambdas passed by value, and fields of __constant__ variables all look the same to the rest of the engine, which
// speaks of slots, never of parameters: footprints, guards, specialisation, aliasing, signatures, lifting.
struct Slot {
  enum Source : uint8_t { Param, Const } source = Param;
  ParamKind kind = ParamKind::UInt;  // never Bytes. Pointer: some address in the kernel is rooted at this value
  uint8_t size = 4;                  // 1, 2, 4 or 8 bytes
  uint16_t index = 0;                // Param: into KernelInfo::params. Const: into KernelInfo::globals
  uint32_t offset = 0;               // Param: from the start of the packed parameter block. Const: from the start of the variable
  bool operator==(const Slot&) const = default;
};

enum class FtzMode : uint8_t {
  Ieee,    // no .ftz anywhere: MXCSR 0x1F80, denormals are kept
  Mxcsr,   // every fp32 operation is .ftz and there is no fp64: run with MXCSR 0x9FC0 (FTZ|DAZ), nothing explicit in the IR
  Mixed,   // the IR flushes explicitly where .ftz asked for it: MXCSR 0x1F80
};

struct KernelInfo {
  std::string name;                  // as in the PTX (mangled)
  std::vector<ParamInfo> params;     // in order; packed at natural alignment
  uint32_t param_bytes = 0;          // size of the packed block; the copy handed to code has >= 64 readable bytes after it
  uint32_t static_shared = 0;        // bytes; dynamic shared memory starts at align16(static_shared)
  uint32_t local_bytes = 0;          // private (.local) bytes per thread that survived SROA
  uint32_t max_block[3] = {0, 0, 0}, required_block[3] = {0, 0, 0};  // .maxntid / .reqntid; 0 = not given

  std::vector<std::string> globals;  // module variables the kernel can reach, sorted. Wherever a list of their storage ranges is passed around
                                     // (`globals`, a span of Range), it has this order
  std::vector<Slot> slots;           // sorted by (source, index, offset, size)

  bool uses_barrier = false;         // bar.sync, bar.red, barrier.cta
  bool uses_shared = false;          // static or dynamic shared memory
  bool uses_warp_ops = false;        // shfl, vote, match, redux, bar.warp.sync, activemask, or laneid/warpid
  bool uses_atomics = false;         // device-scope atomics
  bool uses_ordered_atomics = false; // an atomic whose old value is used, or a floating-point atomic: thread order is visible
  bool uses_f64 = false, uses_f16 = false;
  bool uses_recursion = false;       // recursive calls survived inlining (the only calls to device functions that can)
  bool may_spin = false;             // some loop can only be left when another thread writes: its exit depends on an atomic, or on a load that is volatile or
                                     // reads memory the kernel also writes, and nothing in the loop bounds the number of iterations. See "progress" in
                                     // kernel_ir.h. When unsure: true
  bool host_visible_effects = false; // vprintf, malloc/free, assert: never skip, never duplicate, never re-run a launch of this kernel
  bool gid_only = false;             // tid and ctaid occur only as ctaid*ntid+tid, per axis: the code depends on the position in the grid, not on the
                                     // cut into blocks. ntid and nctaid may occur anywhere: they are constants of the launch
  bool extent_free = false;          // gid_only, and ntid/nctaid have no other use at all: launches of an exact extent are legal (gwLaunchRange)
  bool contracted = false;           // lowered with GW_CONTRACT_FMA
  FtzMode ftz = FtzMode::Ieee;

  // The mode to run under. `contract`: the relaxations allowed for the launch; GW_CONTRACT_FTZ has no effect on kernels with fp64.
  uint32_t mxcsr(uint32_t contract) const {
    return ftz == FtzMode::Mxcsr || ((contract & GW_CONTRACT_FTZ) && !uses_f64) ? 0x9FC0u : 0x1F80u;
  }
  // Threads may run in any order and grouping: no barrier, no shared memory, no warp operation, no waiting for each other.
  bool free_iteration_space() const { return !uses_barrier && !uses_shared && !uses_warp_ops && !may_spin; }
};

// Value of a slot, zero-extended. params: the packed block. globals: storage of KernelInfo::globals. Reads the variable's memory as it is NOW: right when
// the launch is about to run; the planner, which looks ahead, has rules for variables that a pending operation writes (planner/graph.h).
inline uint64_t load_slot(const Slot& s, const void* params, std::span<const Range> globals) {
  const char* base = s.source == Slot::Param ? static_cast<const char*>(params) : reinterpret_cast<const char*>(globals[s.index].lo);
  uint64_t v = 0;
  std::memcpy(&v, base + s.offset, s.size);
  return v;
}
inline void load_slots(const KernelInfo& k, const void* params, std::span<const Range> globals, uint64_t* out) {
  for (const Slot& s : k.slots) *out++ = load_slot(s, params, globals);
}
constexpr int64_t sign_extend(uint64_t v, uint32_t bytes) { const int s = int(64 - 8 * bytes); return int64_t(v << s) >> s; }

}  // namespace gw
