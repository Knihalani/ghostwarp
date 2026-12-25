// build.cpp - one CompileSpec to entry points: disk cache, back end, compiler, linker.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "base/env.h"
#include "jit/engine/contain.h"
#include "jit/engine/impl.h"

namespace gw::jit {

namespace {

constexpr const char* kPrefix = "gw_";  // of emitted symbols: every variant is linked on its own

// What a back end and the compiler produced: everything that does not depend on addresses, or finished native code.
struct Package {
  std::string object;
  std::array<std::string, 5> names;  // blocks, box, inlined, threads, log_blocks
  CodeTraits traits;
  Emitted::Native native;
};

CacheKey code_key(const KernelData& k, const CompileSpec& spec) {
  return CacheKey{}.mix(toolchain_hash()).mix(k.content_hash).mix(spec.key()).mix(0xC0DE);
}

std::string encode(const Package& p) {
  Writer w;
  for (const std::string& n : p.names) w.bytes(n);
  w.pod(uint64_t(p.traits.guards.size()));
  for (const Guard& g : p.traits.guards) { w.pod(g.kind); w.pod(g.a); w.pod(g.b); w.pod(g.value); w.pod(g.value2); }
  w.pod(p.traits.used_contract);
  w.pod(p.traits.chunk);
  w.pod(p.traits.max_threads_per_call);
  w.pod(std::array<uint32_t, 3>{p.traits.frame_fixed, p.traits.frame_per_block_thread, p.traits.frame_per_call_thread});
  w.bytes(p.traits.notes);
  w.bytes(p.object);
  return w.take();
}
std::optional<Package> decode(std::string_view text) {
  Reader r(text);
  Package p;
  for (std::string& n : p.names) n = r.bytes();
  p.traits.guards.resize(r.count(21));
  for (Guard& g : p.traits.guards) { g.kind = r.pod<Guard::Kind>(); g.a = r.pod<uint16_t>(); g.b = r.pod<uint16_t>(); g.value = r.pod<uint64_t>(); g.value2 = r.pod<uint64_t>(); }
  p.traits.used_contract = r.pod<uint32_t>();
  const auto chunk = r.pod<std::array<uint32_t, 3>>();
  std::copy(chunk.begin(), chunk.end(), p.traits.chunk);
  p.traits.max_threads_per_call = r.pod<uint64_t>();
  const auto frame = r.pod<std::array<uint32_t, 3>>();
  p.traits.frame_fixed = frame[0], p.traits.frame_per_block_thread = frame[1], p.traits.frame_per_call_thread = frame[2];
  p.traits.notes = r.bytes();
  p.object = r.bytes();
  if (!r.done() || p.names[0].empty()) return std::nullopt;
  return p;
}

// Runs on a helper thread. Everything it uses is owned by it or never destroyed.
Expected<Package> emit(const Backend& backend, const KernelData& k, const CompileSpec& spec, const std::map<std::string, void*, std::less<>>& variables) {
  llvm::LLVMContext ctx;
  std::string problems;
  collect_diagnostics(ctx, &problems);
  Expected<std::unique_ptr<llvm::Module>> m = parse_kernel(k, ctx);
  if (!m.ok()) return m.error();
  const CodeTarget target{spec.isa, spec.fp16, spec.bf16, spec.effort};
  BackendInput in;
  in.module = std::move(*m);
  in.kernel = in.module->getFunction(k.info.name);
  in.ctx = &ctx;
  in.info = &k.info;
  in.summary = &k.summary;
  in.tm = &target_machine(target);
  in.symbol_prefix = kPrefix;
  in.resolve = [&variables](std::string_view name) {
    const auto at = variables.find(name);
    return at != variables.end() ? at->second : runtime_symbol(name);
  };
  Expected<Emitted> e = backend.emit(std::move(in), spec);
  if (!e.ok()) return e.error();
  if (!problems.empty()) return Error{GW_ERROR_COMPILE, problems};
  Package p;
  p.traits = std::move(e->traits);
  if (!e->module) {
    if (!e->native.blocks) return Error{GW_ERROR_COMPILE, "the back end returned neither IR nor code"};
    p.native = std::move(e->native);
    return p;
  }
  p.names = {e->blocks, e->box, e->inlined, e->threads, e->log_blocks};
  if (p.names[0].empty()) return Error{GW_ERROR_COMPILE, "the back end emitted no Blocks entry"};
  for (const std::string& name : p.names) {
    if (llvm::Function* f = name.empty() ? nullptr : e->module->getFunction(name)) {
      f->setLinkage(llvm::GlobalValue::ExternalLinkage);
      f->setVisibility(llvm::GlobalValue::DefaultVisibility);
    }
  }
  std::string dump;
  if (!config().dump_dir.empty()) {
    char key[24];
    std::snprintf(key, sizeof key, ".%016llx", static_cast<unsigned long long>(spec.key()));
    dump = k.info.name + "." + backend_name(spec.backend) + key;
    if (spec.backend != BackendId::Interp) {
      llvm::LLVMContext own;
      if (auto canonical = parse_kernel(k, own); canonical.ok()) dump_module(k.info.name + ".canonical.ll", **canonical);
    }
  }
  const bool flush = k.info.mxcsr(spec.contract) != 0x1F80;
  Expected<std::string> object = compile_object(*e->module, target, flush, dump);
  if (!object.ok()) return object.error();
  p.object = std::move(*object);
  return p;
}

Expected<BuiltCode> attach(Package p, const CompileSpec& spec, std::map<std::string, void*, std::less<>> variables) {
  BuiltCode b;
  b.variant.spec = spec;
  std::array<void*, 5> at = {p.native.blocks, p.native.box, p.native.inlined, p.native.threads, p.native.log_blocks};
  b.owner = p.native.owner;
  if (!p.native.blocks) {
    auto names = p.names;
    std::string why;
    Expected<std::shared_ptr<LoadedCode>> code = contained<std::shared_ptr<LoadedCode>>("link", [object = std::move(p.object), names, variables = std::move(variables)] {
      return load_object(object, names, [&](std::string_view name) {
        const auto v = variables.find(name);
        return v != variables.end() ? v->second : runtime_symbol(name);
      });
    });
    if (!code.ok()) {
      if (!code.error().detail.starts_with("link: link: ")) abandon_session();  // not an ordinary error: the linker crashed or hangs
      return code.error();
    }
    for (size_t i = 0; i < at.size(); i++) {
      at[i] = (*code)->symbols[i];
      if (!names[i].empty() && !at[i]) return Error{GW_ERROR_COMPILE, "the back end did not define " + names[i]};
    }
    b.variant.code_bytes = uint32_t((*code)->code_bytes);
    b.owner = std::move(*code);
  }
  b.variant.traits = std::move(p.traits);
  b.variant.blocks = reinterpret_cast<GwBlocksFn>(at[0]);
  b.variant.box = reinterpret_cast<GwBoxFn>(at[1]);
  b.variant.inlined = reinterpret_cast<gwInlineEntry>(at[2]);
  b.variant.threads = reinterpret_cast<GwThreadsFn>(at[3]);
  b.variant.log_blocks = reinterpret_cast<GwLogBlocksFn>(at[4]);
  return b;
}

}  // namespace

bool on_disk(const KernelData& k, const CompileSpec& spec) { return engine().disk.contains(code_key(k, spec)); }

Expected<BuiltCode> build_code(std::shared_ptr<const KernelData> k, const CompileSpec& spec, std::map<std::string, void*, std::less<>> variables) {
  EngineState& e = engine();
  const CacheKey key = code_key(*k, spec);
  if (auto text = e.disk.load(key)) {
    if (auto p = decode(*text)) {
      Expected<BuiltCode> b = attach(std::move(*p), spec, variables);
      if (b.ok()) {
        e.disk_hits++;
        return b;
      }
    }
  }
  const Backend* backend = e.backends[size_t(spec.backend)].load(std::memory_order_acquire);
  if (!backend) return unsupported(std::string("there is no back end ") + backend_name(spec.backend));
  const uint64_t start = now_ns();
  Expected<Package> p = contained<Package>("compile", [backend, k, spec, variables] { return emit(*backend, *k, spec, variables); });
  Expected<BuiltCode> b = Error{};
  if (p.ok()) {
    if (!p->native.blocks) e.disk.store(key, encode(*p));
    b = attach(std::move(*p), spec, std::move(variables));
  } else {
    b = p.error();
  }
  const uint64_t ns = now_ns() - start;
  e.compile_ns += ns;
  if (b.ok()) {
    e.compiles++;
    log(2, "%s: compiled %s in %.1f ms, %u bytes: %s", k->info.name.c_str(), backend_name(spec.backend), double(ns) * 1e-6, b->variant.code_bytes, b->variant.traits.notes.c_str());
  } else {
    e.failures++;
    log(b.code() == GW_ERROR_NOT_SUPPORTED ? 2 : 1, "%s: %s failed: %s", k->info.name.c_str(), backend_name(spec.backend), b.error().detail.c_str());
  }
  return b;
}

}  // namespace gw::jit
