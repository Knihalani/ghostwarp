// program.cpp - loading, lowering on first use, module variables.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cstring>

#include "base/env.h"
#include "jit/engine/contain.h"
#include "jit/engine/impl.h"
#include "runtime/arena.h"

namespace gw::jit {

// --- KernelTable

Expected<Kernel*> KernelTable::get(const std::string& key, const std::function<Expected<std::unique_ptr<Kernel>>()>& make) {
  std::unique_lock lock(m_);
  std::shared_ptr<Entry>& found = entries_[key];
  if (!found) {
    auto entry = found = std::make_shared<Entry>();
    lock.unlock();
    Expected<std::unique_ptr<Kernel>> made = make();
    lock.lock();
    if (made.ok()) entry->kernel = std::move(*made);
    else entry->error = made.error();
    entry->ready = true;
    ready_.notify_all();
    if (entry->kernel) return entry->kernel.get();
    return entry->error;
  }
  auto entry = found;  // the map may change while we wait
  ready_.wait(lock, [&] { return entry->ready; });
  if (entry->kernel) return entry->kernel.get();
  return entry->error;
}

void KernelTable::remove(const std::function<bool(Kernel&)>& which) {
  std::vector<std::shared_ptr<Entry>> dead;  // destroyed outside the lock: a kernel waits for its background work
  std::unique_lock lock(m_);
  for (auto i = entries_.begin(); i != entries_.end();) {
    ready_.wait(lock, [&] { return i->second->ready; });
    if (i->second->kernel && !which(*i->second->kernel)) { ++i; continue; }
    if (i->second->kernel) dead.push_back(i->second);
    i = i->second->kernel ? entries_.erase(i) : std::next(i);
  }
  lock.unlock();
}

void KernelTable::for_each(const std::function<void(Kernel&)>& fn) {
  std::vector<std::shared_ptr<Entry>> all;
  {
    std::lock_guard lock(m_);
    for (auto& [key, e] : entries_) if (e->ready && e->kernel) all.push_back(e);
  }
  for (auto& e : all) fn(*e->kernel);
}

// --- Program

Expected<std::shared_ptr<Program>> make_program(std::shared_ptr<const Frontend> front, const ProgramOptions& options) {
  auto impl = std::make_unique<Program::Impl>();
  impl->front = std::move(front);
  impl->options = options;
  for (const ptx::GlobalVar& v : impl->front->globals()) impl->variables[v.name] = &v;
  Program::Impl* p = impl.get();
  auto program = std::make_shared<Program>(std::move(impl));
  p->self = program.get();
  if (options.eager) {
    for (const std::string& name : p->front->kernels()) {
      Expected<Kernel*> k = program->kernel(name);
      if (!k.ok()) return k.error();
    }
  }
  return program;
}

Expected<std::shared_ptr<Program>> Program::load(std::span<const std::string_view> images, const ProgramOptions& options) {
  if (!config().dump_dir.empty()) {
    for (std::string_view image : images) dump_text("program." + std::to_string(hash_bytes(image.data(), image.size())) + ".ptx", image);
  }
  Expected<std::shared_ptr<const Frontend>> front = make_frontend(images);
  if (!front.ok()) return front.error();
  return make_program(std::move(*front), options);
}

Program::Program(std::unique_ptr<Impl> i) : p_(std::move(i)) {}

Program::~Program() {
  Impl& p = *p_;
  auto involved = [&](Kernel& k) {
    const std::vector<Impl*>& all = Kernel::Impl::of(k).programs;
    return std::find(all.begin(), all.end(), &p) != all.end();
  };
  engine().joint.remove(involved);
  p.kernels.remove([](Kernel&) { return true; });
  for (auto& [name, s] : p.storage) {
    if (s.bound) rt::arena_unregister(s.address);
    else if (s.address) rt::arena_free(s.address);
  }
}

std::span<const std::string> Program::kernel_names() const { return p_->front->kernels(); }

Expected<std::shared_ptr<const KernelData>> Program::Impl::lower(const std::string& kernel) const {
  const bool contract = options.contract & GW_CONTRACT_FMA;
  CacheKey key = CacheKey{}.mix(toolchain_hash()).mix(front->hash()).mix(hash_bytes(kernel.data(), kernel.size())).mix(contract);
  if (auto text = engine().disk.load(key)) {
    if (auto k = decode_kernel(*text); k && k->info.name == kernel) return k;
  }
  Expected<std::shared_ptr<const KernelData>> k = contained<std::shared_ptr<const KernelData>>(
      "kernel " + kernel, [front = front, kernel, contract]() -> Expected<std::shared_ptr<const KernelData>> {
        llvm::LLVMContext ctx;
        std::string problems;
        collect_diagnostics(ctx, &problems);
        Expected<ptx::Lowered> low = front->lower(kernel, ctx, {.contract = contract});
        if (!low.ok()) return low.error();
        dump_module(kernel + ".lowered.ll", *low->module);
        return make_kernel_data(*low->module, std::move(low->info));
      });
  if (k.ok()) engine().disk.store(key, encode_kernel(**k));
  return k;
}

Expected<Kernel*> Program::kernel(std::string_view name) {
  Impl& p = *p_;
  const auto names = p.front->kernels();
  if (std::find(names.begin(), names.end(), name) == names.end()) return Error{GW_ERROR_NOT_FOUND, "no kernel " + std::string(name) + " in this module"};
  return p.kernels.get(std::string(name), [&]() -> Expected<std::unique_ptr<Kernel>> {
    Expected<std::shared_ptr<const KernelData>> data = p.lower(std::string(name));
    if (!data.ok()) return data.error();
    VariableMap variables;
    for (const std::string& g : (*data)->info.globals) variables[g] = {&p, g};
    std::unique_ptr<Kernel> k = make_kernel(p, {&p}, std::move(*data), std::move(variables));
    Kernel::Impl::of(*k).interpretable = p.front->source() != nullptr;
    return k;
  });
}

// --- module variables

const ptx::GlobalVar* Program::Impl::find(std::string_view name) const {
  const auto at = variables.find(name);
  return at == variables.end() ? nullptr : at->second;
}

namespace {
uint32_t memory_kind(const ptx::GlobalVar& v) { return v.is_managed ? GW_MEM_MANAGED : GW_MEM_DEVICE; }
}  // namespace

// Initial values may refer to each other in circles, so everything gets an address first and its contents after that.
Expected<Program::Impl::Storage> Program::Impl::allocate(const ptx::GlobalVar& first) {
  std::vector<const ptx::GlobalVar*> fresh{&first};
  auto give_up = [&](Error e) {
    for (const ptx::GlobalVar* v : fresh) {
      const auto at = storage.find(v->name);
      if (at == storage.end() || at->second.bound) continue;
      rt::arena_free(at->second.address);
      storage.erase(at);
    }
    return e;
  };
  for (size_t i = 0; i < fresh.size(); i++) {
    const ptx::GlobalVar& v = *fresh[i];
    if (v.is_extern || !v.size) return give_up({GW_ERROR_NOT_FOUND, "variable " + v.name + " is declared extern and defined nowhere"});
    void* memory = rt::arena_alloc(v.size, memory_kind(v));
    if (!memory) return give_up({GW_ERROR_OUT_OF_MEMORY, "variable " + v.name});
    storage[v.name] = {memory, v.size, memory_kind(v), false};
    for (const ptx::GlobalVar::Reloc& r : v.relocs) {
      if (r.is_function || storage.count(r.symbol)) continue;
      const ptx::GlobalVar* target = find(r.symbol);
      if (!target) return give_up({GW_ERROR_NOT_FOUND, "variable " + v.name + " refers to " + r.symbol + ", which does not exist"});
      if (std::find(fresh.begin(), fresh.end(), target) == fresh.end()) fresh.push_back(target);
    }
  }
  for (const ptx::GlobalVar* v : fresh) initialise(*v, storage[v->name].address);
  return storage[first.name];
}

void Program::Impl::initialise(const ptx::GlobalVar& v, void* memory) const {
  if (v.init.empty()) std::memset(memory, 0, v.size);
  else std::memcpy(memory, v.init.data(), std::min<size_t>(v.size, v.init.size()));
  for (const ptx::GlobalVar::Reloc& r : v.relocs) {
    const uint64_t value = r.is_function ? front->function_token(r.symbol) : reinterpret_cast<uint64_t>(storage.find(r.symbol)->second.address);
    const uint64_t patched = value + uint64_t(r.addend);
    if (r.offset + 8 <= v.size) std::memcpy(static_cast<char*>(memory) + r.offset, &patched, 8);
  }
}

Expected<Program::Global> Program::global(std::string_view name) {
  Impl& p = *p_;
  const ptx::GlobalVar* v = p.find(name);
  if (!v) return Error{GW_ERROR_NOT_FOUND, "no variable " + std::string(name) + " in this module"};
  std::lock_guard lock(p.storage_mutex);
  if (const auto at = p.storage.find(name); at != p.storage.end()) return Global{at->second.address, at->second.size, v->is_const};
  Expected<Impl::Storage> s = p.allocate(*v);
  if (!s.ok()) return s.error();
  return Global{s->address, s->size, v->is_const};
}

gwResult Program::bind_global(std::string_view name, void* memory, size_t size, uint32_t flags) {
  Impl& p = *p_;
  const ptx::GlobalVar* v = p.find(name);
  if (!v) return set_error({GW_ERROR_NOT_FOUND, "no variable " + std::string(name) + " in this module"});
  const std::string text(name);
  if (!memory || size < v->size) return set_error({GW_ERROR_INVALID_VALUE, "storage for " + text + " is too small"});
  if (flags != GW_MEM_DEVICE && flags != GW_MEM_MANAGED) return set_error({GW_ERROR_INVALID_VALUE, "storage for " + text + ": bad flags"});
  std::lock_guard lock(p.storage_mutex);
  if (p.storage.count(text)) return set_error({GW_ERROR_INVALID_VALUE, "variable " + text + " has storage already"});
  if (gwResult r = rt::arena_register(memory, size, flags); r != GW_OK) return set_error({r, "cannot register storage for " + text});
  p.storage[text] = {memory, size, flags, true};
  // Whatever its initial value refers to needs an address now.
  for (const ptx::GlobalVar::Reloc& r : v->relocs) {
    if (r.is_function || p.storage.count(r.symbol)) continue;
    const ptx::GlobalVar* target = p.find(r.symbol);
    Expected<Impl::Storage> s = target ? p.allocate(*target) : Expected<Impl::Storage>(Error{GW_ERROR_NOT_FOUND, "variable " + r.symbol + " does not exist"});
    if (!s.ok()) {
      rt::arena_unregister(memory);
      p.storage.erase(text);
      return set_error(s.error());
    }
  }
  p.initialise(*v, memory);
  return GW_OK;
}

}  // namespace gw::jit
