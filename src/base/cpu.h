// cpu.h - what this machine can do. FROZEN CONTRACT.
//
// Every use of an instruction set beyond the build baseline (x86-64-v3) goes through isa() and the use_*() functions. Files compiled for a higher ISA are
// declared with gw_isa_sources() in CMake and must keep everything except their entry points in an anonymous namespace, and include
// only C headers, <immintrin.h> and headers without inline functions: an inline function compiled there could be picked by the linker
// for the whole program.
#pragma once
#include <cstdint>
#include <span>
#include <string>

namespace gw {

// Ordered. gw_isa_sources() compiles for exactly the features that detection tests for a tier (isa_features(); a unit test compares the two).
enum class Isa : uint8_t {
  Generic = 0,                      // baseline code without intrinsics
  Avx2 = 1,                         // x86-64-v3
  Avx512Base = 2,                   // + F CD BW DQ VL = x86-64-v4: Skylake-SP and later. All that the JIT and floating-point library kernels need
  Avx512 = 3,                       // + VBMI VBMI2 VNNI BITALG VPOPCNTDQ IFMA GFNI: Ice Lake server, Zen 4 and later
  Amx = 4,                          // + AMX-TILE AMX-INT8 AMX-BF16 AVX512-BF16: Sapphire Rapids and later
};
const char* isa_name(Isa);          // "generic", "avx2", "avx512base", "avx512", "amx"

struct CpuCaps {
  Isa best = Isa::Generic;          // what the hardware and the kernel support (AMX includes the arch_prctl permission)
  bool avx512_fp16 = false, avx512_bf16 = false;  // not implied by any tier: hypervisors mask them separately
  bool fast_gather = false;         // vgatherdps beats scalar loads for in-cache data on this family
  uint32_t cores = 1;               // logical CPUs in the affinity mask
  uint32_t physical_cores = 1;      // distinct physical cores among them
  uint32_t smt = 1;                 // logical CPUs per physical core
  double quota = 0;                 // CPU time limit of the cgroup in CPUs, 0 = none. With a quota idle workers should sleep soon: spinning is charged
  uint32_t slots = 1;               // default number of worker slots: one per physical core, no more than the quota rounded up
  uint64_t l1d = 32768, l2 = 1048576, l3 = 0;  // bytes. l1d and l2: the share of one slot (halved if GW_THREADS asks for more slots than physical cores).
                                    // l3: total
  double tsc_ghz = 0;               // invariant TSC frequency
  std::string name;                 // brand string
};
const CpuCaps& cpu();
Isa isa();                          // min(cpu().best, GW_ISA, GW_AMX): use this for dispatch
bool use_fp16();                    // AVX512-FP16 may be used: the hardware has it and isa() >= Avx512
bool use_bf16();                    // AVX512-BF16, likewise

// Which feature belongs to which tier. `macro` is the compiler's predefined macro.
struct IsaFeature { const char* macro; Isa tier; bool present; };
std::span<const IsaFeature> isa_features();

inline uint64_t tsc() { return __builtin_ia32_rdtsc(); }
uint64_t now_ns();                  // CLOCK_MONOTONIC
double tsc_to_ns(uint64_t ticks);

}  // namespace gw
