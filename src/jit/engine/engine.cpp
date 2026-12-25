// engine.cpp - the process-wide part: back ends, joint kernels, code for drivers of other modules.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Linker/Linker.h>

#include <algorithm>

#include "base/env.h"
#include "jit/engine/contain.h"
#include "jit/engine/impl.h"
#include "reform/reform.h"
#include "tier0/tier0.h"
#include "vec/vec.h"

namespace gw::jit {

EngineState::EngineState() : disk(config().cache_dir) {
  auto add = [&](std::unique_ptr<Backend> b) {
    if (!b) return;
    const size_t id = size_t(b->id());
    backends[id] = b.release();
  };
  add(make_interp_backend());
  add(vec::make_scalar_backend());
  add(tier0::make_tier0_backend());
  add(vec::make_wfv_backend());
  add(reform::make_reform_backend());
}
EngineState& engine() {
  static EngineState* e = new EngineState;
  return *e;
}

struct Engine::Impl {};
Engine::Engine() : p_(new Impl) {}
Engine& Engine::get() {
  static Engine* e = new Engine;
  return *e;
}

void Engine::register_backend(std::unique_ptr<Backend> b) {
  const size_t id = size_t(b->id());
  engine().backends[id].store(b.release(), std::memory_order_release);
}
void Engine::submit_background(std::function<void()> job) {
  // Guarded: these jobs of other modules call LLVM too.
  engine().queue.submit(Urgency::Background, nullptr, [job = std::move(job)] {
    std::string why;
    if (!run_guarded(job, &why)) log(1, "background job: %s", why.c_str());
  });
}
void Engine::wait_idle() { engine().queue.wait_idle(); }
void Engine::close() {
  // Without a disk cache nobody profits from code that is compiled now. With one the next process does, but nobody likes to wait at the end of a program.
  engine().queue.close(std::chrono::milliseconds(engine().disk.enabled() ? 1000 : 0));
}
Engine::Counters Engine::counters() const {
  const EngineState& e = engine();
  return {e.compiles, e.cache_hits, e.disk_hits, e.fallbacks, e.failures, double(e.compile_ns) * 1e-6};
}

namespace {

// Module variables of several kernels under one roof. A variable that two parts share is one symbol. Those of the first program keep their names; others get the
// position of their program among the parts as a suffix, so the names, and with them the hash of the joint code, are the same in every process.
struct JointNames {
  std::vector<Program::Impl*> programs;
  VariableMap variables;                                    // new name -> variable
  std::vector<std::map<std::string, std::string>> renamed;  // per part: old name -> new name
};
JointNames joint_names(std::span<Kernel* const> parts) {
  JointNames j;
  for (Kernel* part : parts) {
    for (Program::Impl* p : Kernel::Impl::of(*part).programs) {
      if (std::find(j.programs.begin(), j.programs.end(), p) == j.programs.end()) j.programs.push_back(p);
    }
  }
  for (Kernel* part : parts) {
    auto& names = j.renamed.emplace_back();
    for (const auto& [symbol, v] : Kernel::Impl::of(*part).variables) {
      const auto position = std::find(j.programs.begin(), j.programs.end(), v.program) - j.programs.begin();
      const std::string name = position ? v.name + ".p" + std::to_string(position) : v.name;
      names[symbol] = name;
      j.variables[name] = v;
    }
  }
  return j;
}

void rename_variables(llvm::Module& m, const std::map<std::string, std::string>& names) {
  // In two steps, because a new name may be the old name of another variable.
  std::vector<std::pair<llvm::GlobalValue*, const std::string*>> all;
  for (const auto& [from, to] : names) {
    if (llvm::GlobalValue* g = m.getNamedValue(from); g && from != to) all.push_back({g, &to});
  }
  for (auto& [g, to] : all) g->setName("gw.renamed");
  for (auto& [g, to] : all) g->setName(*to);
}

Expected<std::map<std::string, void*, std::less<>>> addresses_of(const JointNames& j) {
  std::map<std::string, void*, std::less<>> all;
  for (const auto& [symbol, v] : j.variables) {
    Expected<Program::Global> g = v.program->self->global(v.name);
    if (!g.ok()) return g.error();
    all[symbol] = g->address;
  }
  return all;
}

// One module with the bodies of all parts as internal functions.
Expected<std::unique_ptr<llvm::Module>> join_bodies(std::span<Kernel* const> parts, const JointNames& names, llvm::LLVMContext& ctx, std::vector<llvm::Function*>* bodies) {
  std::unique_ptr<llvm::Module> all;
  auto body = [](size_t i) { return "gw.part" + std::to_string(i); };
  for (size_t i = 0; i < parts.size(); i++) {
    Expected<std::unique_ptr<llvm::Module>> m = parse_kernel(*Kernel::Impl::of(*parts[i]).data, ctx);
    if (!m.ok()) return m.error();
    (*m)->getFunction(parts[i]->name())->setName(body(i));
    rename_variables(**m, names.renamed[i]);
    if (!all) all = std::move(*m);
    else if (llvm::Linker::linkModules(*all, std::move(*m))) return Error{GW_ERROR_COMPILE, "cannot link the bodies of " + parts[0]->name() + " and " + parts[i]->name()};
  }
  for (size_t i = 0; i < parts.size(); i++) {
    llvm::Function* f = all->getFunction(body(i));
    f->setLinkage(llvm::GlobalValue::InternalLinkage);
    bodies->push_back(f);
  }
  return all;
}

// The denormal mode under which all parts mean what they mean alone. A part without fp32 arithmetic runs under any.
Expected<FtzMode> joint_mode(std::span<Kernel* const> parts) {
  std::optional<FtzMode> mode;
  for (Kernel* k : parts) {
    if (!k->summary().fp_ops && !k->summary().math_calls && k->info().ftz != FtzMode::Mixed) continue;
    const FtzMode own = k->info().ftz == FtzMode::Mxcsr ? FtzMode::Mxcsr : FtzMode::Ieee;
    if (mode && *mode != own) return unsupported("kernels with different treatment of denormals cannot be joined");
    mode = own;
  }
  return mode.value_or(FtzMode::Ieee);
}

}  // namespace

Expected<Kernel*> Engine::derive_joint(std::span<Kernel* const> parts, const std::string& key,
                                       const std::function<gwResult(llvm::Module&, std::span<llvm::Function* const>, KernelInfo*)>& xform) {
  if (parts.empty()) return Error{GW_ERROR_INVALID_VALUE, "derive_joint without kernels"};
  std::string full_key = key;
  for (Kernel* k : parts) full_key += "|" + std::to_string(k->id());
  return engine().joint.get(full_key, [&]() -> Expected<std::unique_ptr<Kernel>> {
    const JointNames names = joint_names(parts);
    Expected<FtzMode> mode = joint_mode(parts);
    if (!mode.ok()) return mode.error();
    KernelInfo info;
    info.ftz = *mode;
    info.contracted = std::all_of(parts.begin(), parts.end(), [](Kernel* k) { return k->info().contracted; });
    uint64_t hash = hash_bytes(key.data(), key.size());
    for (Kernel* k : parts) {
      hash = hash_combine(hash, k->content_hash());
      info.static_shared = std::max(info.static_shared, k->info().static_shared);
    }
    char name[32];
    std::snprintf(name, sizeof name, "joint_%016llx", static_cast<unsigned long long>(hash));
    info.name = name;

    Expected<std::shared_ptr<const KernelData>> data = Error{};
    std::string why;
    const bool ok = run_guarded([&] {
      llvm::LLVMContext ctx;
      std::string problems;
      collect_diagnostics(ctx, &problems);
      std::vector<llvm::Function*> bodies;
      Expected<std::unique_ptr<llvm::Module>> m = join_bodies(parts, names, ctx, &bodies);
      if (!m.ok()) { data = m.error(); return; }
      if (gwResult r = xform(**m, bodies, &info); r != GW_OK) { data = Error{r, std::string(error_detail())}; return; }
      data = make_kernel_data(**m, std::move(info));
    }, &why);
    if (!ok) return Error{GW_ERROR_COMPILE, "joint kernel " + key + ": " + why};
    if (!data.ok()) return data.error();
    VariableMap variables;
    for (const std::string& g : (*data)->info.globals) {
      const auto at = names.variables.find(g);
      if (at == names.variables.end()) return Error{GW_ERROR_NOT_FOUND, "joint kernel " + key + ": no module variable " + g};
      variables[g] = at->second;
    }
    return make_kernel(*Kernel::Impl::of(*parts[0]).program, names.programs, std::move(*data), std::move(variables));
  });
}

Expected<Emitted> Engine::emit_ir(std::span<Kernel* const> parts, uint32_t which, const CompileSpec& wanted, llvm::LLVMContext& ctx) {
  if (which >= parts.size()) return Error{GW_ERROR_INVALID_VALUE, "emit_ir: no such part"};
  Kernel::Impl& k = Kernel::Impl::of(*parts[which]);
  const CompileSpec spec = k.complete(wanted, kBlocks);
  const Backend* backend = engine().backends[size_t(spec.backend)].load(std::memory_order_acquire);
  if (!backend) return unsupported(std::string("there is no back end ") + backend_name(spec.backend));
  const JointNames names = joint_names(parts);
  Expected<Emitted> out = Error{};
  std::string why, problems;
  const bool ok = run_guarded([&] {
    Expected<std::unique_ptr<llvm::Module>> m = parse_kernel(*k.data, ctx);
    if (!m.ok()) { out = m.error(); return; }
    rename_variables(**m, names.renamed[which]);
    BackendInput in;
    in.module = std::move(*m);
    in.kernel = in.module->getFunction(k.data->info.name);
    in.ctx = &ctx;
    in.info = &k.data->info;
    in.summary = &k.data->summary;
    in.tm = &target_machine({spec.isa, spec.fp16, spec.bf16, spec.effort});
    char prefix[48];
    std::snprintf(prefix, sizeof prefix, "part%u_%016llx_", which, static_cast<unsigned long long>(spec.key()));
    in.symbol_prefix = prefix;
    in.resolve = [](std::string_view name) { return runtime_symbol(name); };
    out = backend->emit(std::move(in), spec);
  }, &why);
  if (!ok) return Error{GW_ERROR_COMPILE, "kernel " + parts[which]->name() + ": " + why};
  if (!out.ok()) return out;
  if (!out->module) return unsupported(std::string(backend_name(spec.backend)) + " produces no IR");
  // Hidden rather than internal: LLVM's linker drops internal functions that nothing in their own module calls. compile() makes them internal.
  for (llvm::Function& f : *out->module) {
    if (f.isDeclaration()) continue;
    if (!f.hasLocalLinkage()) f.setVisibility(llvm::GlobalValue::HiddenVisibility);
    f.removeFnAttr(llvm::Attribute::NoInline);
    f.removeFnAttr(llvm::Attribute::OptimizeNone);
    f.addFnAttr(llvm::Attribute::AlwaysInline);
  }
  return out;
}

Expected<NativeCode> Engine::compile(std::unique_ptr<llvm::Module> m, std::unique_ptr<llvm::LLVMContext> ctx, std::span<Kernel* const> parts,
                                     std::span<const std::string> symbols, const std::string& key) {
  // First of all, because the module must die before its context on every way out, and the parameters would go in the other order.
  struct Work { std::unique_ptr<llvm::LLVMContext> ctx; std::unique_ptr<llvm::Module> m; };
  auto work = std::make_shared<Work>(Work{std::move(ctx), std::move(m)});
  const JointNames names = joint_names(parts);
  auto variables = addresses_of(names);
  if (!variables.ok()) return variables.error();
  Expected<FtzMode> mode = joint_mode(parts);
  if (!mode.ok()) return mode.error();
  const bool flush = *mode == FtzMode::Mxcsr;
  const std::vector<std::string> wanted(symbols.begin(), symbols.end());

  CacheKey disk_key = CacheKey{}.mix(toolchain_hash()).mix(hash_bytes(key.data(), key.size())).mix(isa() == Isa::Amx).mix(uint64_t(isa())).mix(0xD21E);
  for (Kernel* k : parts) disk_key = disk_key.mix(k->content_hash());
  for (const std::string& s : wanted) disk_key = disk_key.mix(hash_bytes(s.data(), s.size()));

  auto link = [&](std::string object) -> Expected<NativeCode> {
    auto code = contained<std::shared_ptr<LoadedCode>>("link", [object = std::move(object), wanted, variables = *variables] {
      return load_object(object, wanted, [&](std::string_view name) {
        const auto v = variables.find(name);
        return v != variables.end() ? v->second : runtime_symbol(name);
      });
    });
    if (!code.ok()) return code.error();
    for (size_t i = 0; i < wanted.size(); i++) {
      if (!(*code)->symbols[i]) return Error{GW_ERROR_NOT_FOUND, "compile: the module does not define " + wanted[i]};
    }
    return NativeCode{*code, (*code)->symbols};
  };
  EngineState& e = engine();
  if (!key.empty()) {
    if (auto object = e.disk.load(disk_key)) {
      if (Expected<NativeCode> code = link(std::move(*object)); code.ok()) {
        e.disk_hits++;
        return code;
      }
    }
  }
  const uint64_t start = now_ns();
  const std::string dump = config().dump_dir.empty() ? "" : "driver." + (key.empty() ? std::to_string(start) : key);
  Expected<std::string> object = contained<std::string>("compile " + key, [work, wanted, flush, dump]() -> Expected<std::string> {
    for (llvm::Function& f : *work->m) {
      if (f.isDeclaration()) continue;
      f.setVisibility(llvm::GlobalValue::DefaultVisibility);
      if (std::find(wanted.begin(), wanted.end(), f.getName()) == wanted.end()) f.setLinkage(llvm::GlobalValue::InternalLinkage);
    }
    return compile_object(*work->m, {isa(), use_fp16(), use_bf16(), 2}, flush, dump);
  });
  e.compile_ns += now_ns() - start;
  if (!object.ok()) {
    e.failures++;
    return object.error();
  }
  e.compiles++;
  if (!key.empty()) e.disk.store(disk_key, *object);
  return link(std::move(*object));
}

}  // namespace gw::jit
