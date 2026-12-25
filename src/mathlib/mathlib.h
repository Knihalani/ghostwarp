// mathlib.h - math functions for generated code. FROZEN CONTRACT. Module: mathprim.
//
// Names a kernel can call (memory(none) nounwind willreturn, scalar, types from the NAME):
//   __gw_<fn>f, __nv_<fn>f, __nv_<fn>f2 ...   float versions of the libdevice/CUDA names; __gw_<fn>, __nv_<fn>  double
//   exceptions to "trailing f means float": erf, erfc, normcdf and their inverses are double, erff, erfcf, normcdff are float
//   sincos-style functions return {T, T}
// and gw.approx.<fn>.<ty> of base/kernel_ir.h. Guaranteed maximum errors are in the table returned by functions(); they are never worse than the
// bounds in the CUDA programming guide, and results do not depend on lane count, ISA or neighbouring lanes: f(x) is one function.
//
// One function on every ISA does not mean the slow way. vrcp14ps and vrsqrt14ps exist only with AVX-512, and sqrt + div costs 3.9 times as much as seed + refinement on
// this CPU (1.31 against 0.34 cycles per element, prototype), which decides n-body and everything normalising. So: rcp and rsqrt (f32) start from whatever
// seed the ISA has and end in a step whose result provably does not depend on the seed (correct rounding, or one fixed final correction). Proof: a sweep over
// all inputs of two binades, 2^24 values, for the AVX-512, AVX2 and generic seeds, as a test. The approx versions below may skip that step.
#pragma once
#include <cstdint>
#include <span>
#include <string_view>

#include "base/cpu.h"
#include "base/status.h"
#include "base/types.h"

namespace llvm { class Function; class Module; }

namespace gw::mathlib {

struct FunctionInfo {
  std::string_view name;             // canonical scalar name, "expf"
  Ty ty;                             // F32, F64 (F16 goes through F32)
  uint8_t args, results;
  double max_ulp;                    // exhaustively verified for unary F32, bounded by test for the rest
  float cycles_per_lane;             // rough throughput cost for tile selection
  // Unary F32 functions that are monotone in exact arithmetic: the computed f never moves against its direction by more than this many ulps, over all
  // inputs (exhaustive sweep of the shipped code). Interval evaluation widens end points by it. -1: not monotone, or not established.
  float monotone_slack_ulp = -1;
  // Bound of the version for GW_CONTRACT_APPROX_MATH, whose results may differ between ISAs (never between lane counts). 0: there is none, approx changes nothing.
  float approx_max_ulp = 0;
};
std::span<const FunctionInfo> functions();
// Resolves "__gw_expf", "__nv_expf", "gw.approx.sin.f32", ... Null if it is not a math function.
const FunctionInfo* lookup(std::string_view callee);

// Declaration in `m` of the `lanes`-wide version of a scalar math callee: T <lanes x T>(<lanes x T>..., <lanes x i1> mask). lanes: 1, 4, 8, 16 of f32 or 1, 2, 4,
// 8 of f64; wider tiles call it once per register. Values in lanes with a clear mask bit are unspecified and cannot trap or slow the call down.
// Null if callee is not a math function. approx: the launch allows GW_CONTRACT_APPROX_MATH (CompileSpec::contract); report it in CodeTraits::used_contract if
// approx_max_ulp != 0.
llvm::Function* declare_vector(llvm::Module& m, std::string_view callee, uint32_t lanes, bool approx = false);

// Defines every function that declare_vector() declared in `m`, and every scalar math callee still called, as internal always-inline IR.
// Called once, before optimisation. Slow paths stay external calls, see symbols().
gwResult link(llvm::Module& m, Isa isa);

// Out-of-line slow paths that linked code may call; the JIT defines them as absolute symbols.
struct Symbol { const char* name; void* address; };
std::span<const Symbol> symbols();

// Host-side scalar evaluation with identical bits, for the interpreter and for tests. args/result are arrays of the function's type.
bool eval(const FunctionInfo& f, const void* args, void* result);

}  // namespace gw::mathlib
