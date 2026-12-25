// Stub. Prototypes: scratchpad jit-llvmwfv/src/jit.cpp, moonshot-launch-100ns/src/jit.cpp (cache, background thread).
#include "jit/engine.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

namespace gw::jit {

struct Kernel::Impl { std::string name; Program* program = nullptr; KernelInfo info; analysis::KernelSummary summary; };
Kernel::Kernel(std::unique_ptr<Impl> i) : p_(std::move(i)) {}
Kernel::~Kernel() = default;
const std::string& Kernel::name() const { return p_->name; }
uint64_t Kernel::id() const { return 0; }
uint64_t Kernel::content_hash() const { return 0; }
Program& Kernel::program() const { return *p_->program; }
const KernelInfo& Kernel::info() const { return p_->info; }
const analysis::KernelSummary& Kernel::summary() const { return p_->summary; }
std::span<const Range> Kernel::global_ranges() const { return {}; }
Expected<LaunchPlan*> Kernel::plan(Dim3, Dim3, uint32_t, uint32_t) { return not_implemented("Kernel::plan"); }
Expected<const Variant*> Kernel::ensure(LaunchPlan&, const GwLaunch&, uint32_t) { return not_implemented("Kernel::ensure"); }
Expected<const Variant*> Kernel::variant(const CompileSpec&) { return not_implemented("Kernel::variant"); }
void Kernel::request(const CompileSpec&, std::function<void(const Variant*)> done) { if (done) done(nullptr); }
std::shared_ptr<const std::string> Kernel::bitcode() const { return std::make_shared<std::string>(); }
gwResult Kernel::with_ir(const std::function<gwResult(const llvm::Function&)>&) const { return set_error(not_implemented("Kernel::with_ir")); }
Expected<Kernel*> Kernel::derive(const std::string&, const std::function<gwResult(llvm::Module&, llvm::Function&, KernelInfo*)>&) { return not_implemented("Kernel::derive"); }

struct Program::Impl { std::vector<std::string> names; };
Program::Program(std::unique_ptr<Impl> i) : p_(std::move(i)) {}
Program::~Program() = default;
Expected<std::shared_ptr<Program>> Program::load(std::span<const std::string_view>, const ProgramOptions&) { return not_implemented("Program::load"); }
std::span<const std::string> Program::kernel_names() const { return p_->names; }
Expected<Kernel*> Program::kernel(std::string_view) { return not_implemented("Program::kernel"); }
Expected<Program::Global> Program::global(std::string_view) { return not_implemented("Program::global"); }
gwResult Program::bind_global(std::string_view, void*, size_t, uint32_t) { return set_error(not_implemented("Program::bind_global")); }

struct Engine::Impl {};
Engine::Engine() : p_(new Impl) {}
Engine& Engine::get() { static Engine* e = new Engine; return *e; }
Expected<Kernel*> Engine::derive_joint(std::span<Kernel* const>, const std::string&,
                                       const std::function<gwResult(llvm::Module&, std::span<llvm::Function* const>, KernelInfo*)>&) {
  return not_implemented("Engine::derive_joint");
}
Expected<Emitted> Engine::emit_ir(std::span<Kernel* const>, uint32_t, const CompileSpec&, llvm::LLVMContext&) { return not_implemented("Engine::emit_ir"); }
Expected<NativeCode> Engine::compile(std::unique_ptr<llvm::Module>, std::unique_ptr<llvm::LLVMContext>, std::span<Kernel* const>, std::span<const std::string>,
                                     const std::string&) {
  return not_implemented("Engine::compile");
}
void Engine::submit_background(std::function<void()> job) { job(); }
void Engine::wait_idle() {}
void Engine::register_backend(std::unique_ptr<Backend>) {}
Engine::Counters Engine::counters() const { return {}; }

}  // namespace gw::jit
