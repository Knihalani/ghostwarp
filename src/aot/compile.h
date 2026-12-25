// compile.h - from canonical kernel IR to objects and images. Needs LLVM: linked into gwaot and into the compiler library, never into the launch path.
#pragma once
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "analysis/summary.h"
#include "aot/link.h"
#include "aot/profile.h"
#include "base/cpu.h"
#include "base/kernel_info.h"
#include "base/status.h"
#include "jit/backend.h"

namespace llvm { class LLVMContext; class Module; class TargetMachine; }

namespace gw::aot {

// What code is generated for. Named after an instruction set, not after the machine that compiles, so that an image runs on every CPU of the tier.
struct Target {
  Isa isa = Isa::Avx2;
  bool fp16 = false, bf16 = false;
  bool operator==(const Target&) const = default;
};
std::unique_ptr<llvm::TargetMachine> target_machine(const Target& t);  // position independent, small code model

// LLVM's pipeline and code generation. effort as in CompileSpec: 0 and 1 use the fast pipeline, 2 and 3 the full one.
Expected<std::string> object_code(llvm::Module& m, const Target& t, int effort);

// A kernel in canonical form, detached from any context.
struct CanonicalKernel {
  std::string bitcode;
  KernelInfo info;
  analysis::KernelSummary summary;
  uint64_t content = 0;
};
Expected<CanonicalKernel> canonical_from_ir(std::string_view text, KernelInfo info);  // textual IR that is canonical already
// All kernels of a set of PTX texts that the front end can lower. Kernels it refuses are named in *refused with the reason; they stay available through the JIT.
struct CanonicalProgram { std::vector<CanonicalKernel> kernels; ProgramInfo info; uint64_t source = 0; std::vector<Error> refused; };
Expected<CanonicalProgram> canonical_from_ptx(std::span<const std::string_view> texts, uint32_t contract);

struct ObjectVariant { std::string object; VariantInput input; };
Expected<ObjectVariant> compile_variant(const CanonicalKernel& k, const jit::Backend& backend, const jit::CompileSpec& spec, std::string symbol_prefix);

// One variant as an image of its own: what a compile thread needs, and what the cache stores under image_key(k.content, spec.key()). k.summary is computed again.
Expected<std::string> variant_image(CanonicalKernel k, jit::BackendId backend, const jit::CompileSpec& spec);

// Launch shapes worth compiling for ahead of time: from literals in the host code, from a launch profile (profile.h), or given by hand.
struct Shape {
  std::string kernel;                // empty = every kernel
  Dim3 grid{0, 0, 0}, block{0, 0, 0};  // 0 = any
  std::vector<jit::Guard> guards;
};
// The shapes of a launch profile that justify code of their own, matched to kernels by content.
std::vector<Shape> shapes_from_profile(const Profile& profile, const CanonicalProgram& p);
struct BuildOptions {
  std::vector<Target> targets;       // empty = avx2, avx512base, and everything this machine has
  std::vector<Shape> shapes;
  uint32_t entries = jit::kBlocks | jit::kBox | jit::kInline;
  uint32_t contract = 0;
  bool verbose = false;
};
// One image with code for all kernels and targets. Kernels that no back end accepts are listed in *notes and simply have no code in it.
Expected<std::string> build_image(const CanonicalProgram& p, const BuildOptions& o, std::vector<std::string>* notes = nullptr);

}  // namespace gw::aot
